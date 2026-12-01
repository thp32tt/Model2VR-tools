#!/usr/bin/env python3
"""Audit authentic Win32 D3D9 UP Draw -> physical original Present evidence.

This is a PRIVATE-LOG, read-only source diagnostic. A successful COM call,
camera candidate and Present NEVER authenticate Daytona gameplay-world
ownership, camera axes, game units or HMD stereoscopy.
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import struct
from collections import Counter, defaultdict
from pathlib import Path

FIELDS = {"seq", "event", "a0", "a1", "a2", "a3"}
UINT64 = (1 << 64) - 1
MAX_ROWS = 2_000_000
MAX_PENDING = 8192
MAX_CALLERS = 2048
UP_TYPES = {
    "model2_d3d9_up_meta": "projected_xyzrhw",
    "model2_world_up_candidate": "fixed_xyz",
    "model2_d3d9_up_layout": "shader_decl",
    "model2_d3d9_shader_buffer_layout": "shader_decl",
}
JOINS = {
    "model2_d3d9_cpu_up_join_batch": "projected_xyzrhw",
    "model2_d3d9_cpu_shader_up_join_batch": "shader_decl",
}
POPULATIONS = {
    "model2_d3d9_cpu_up_source_cardinality":
        ("projected_xyzrhw", "source_cardinality"),
    "model2_d3d9_cpu_up_fit_population":
        ("projected_xyzrhw", "fit_population"),
    "model2_d3d9_cpu_shader_up_source_cardinality":
        ("shader_decl", "source_cardinality"),
    "model2_d3d9_cpu_shader_up_fit_population":
        ("shader_decl", "fit_population"),
}

def unique_fit_population(rec):
    """Native x86 per-Draw optical points must match genuine eye topology.

    The result is evidence only. Six distinct original projector calls
    cannot be manufactured from reused strip/fan/indexed GPU vertices.
    """
    fit = rec.get("fit_population")
    card = rec.get("source_cardinality")
    join = rec.get("join")
    if fit is None and card is None:
        return False  # historical PRIVATE traces remain diagnostically readable
    if fit is None or card is None or join is None:
        raise ValueError("incomplete original UP fit population")
    inspected, complete = halves(join[0])
    partial, ambiguous = halves(join[1])
    unique, expanded, shared = fit
    distinct, shared_original, aliases = card
    if (not 0 < inspected <= 8 or complete > inspected or
            complete + partial > inspected or ambiguous > inspected or
            distinct > 3 * complete or shared_original > 3 * complete or
            unique != distinct or shared != shared_original or
            expanded != 3 * complete or unique + shared != expanded or
            aliases > partial or aliases > ambiguous):
        raise ValueError("inconsistent original UP fit/eye population")
    return (complete == inspected and not partial and not ambiguous and
            not aliases and unique >= 6)

META = {
    "model2_d3d9_private_vs_digest_lo": "shader_digest_lo",
    "model2_d3d9_private_vs_digest_hi": "shader_digest_hi",
    "model2_d3d9_cpu_projection_fit": "projection_fit",
    "model2_d3d9_cpu_projection_fit_quality": "projection_quality",
    "model2_d3d9_private_clip_depth_fit": "clip_depth_fit",
    "model2_d3d9_up_source_fvf": "fvf",
    "model2_d3d9_source_draw_phase": "draw_phase",
    "model2_d3d9_source_scene_phase": "scene_phase",
    "model2_d3d9_source_texture_upload_lineage": "texture_upload_lineage",
    "model2_d3d9_source_palette_lineage": "palette_lineage",
    "model2_d3d9_source_fixed_function_lineage": "fixed_function_lineage",
    "model2_d3d9_source_raster_mode_lineage": "raster_mode_lineage",
    "model2_d3d9_source_buffer_content_lineage": "buffer_content_lineage",
    "model2_d3d9_source_texture_shape_lineage": "texture_shape_lineage",
    "model2_d3d9_source_gpu_surface_lineage": "gpu_surface_lineage",
    "model2_d3d9_up_layout_frame": "layout_frame",
    "model2_d3d9_shader_buffer_layout_frame": "layout_frame",
    "model2_d3d9_source_pass_context": "context",
    "model2_d3d9_cpu_up_matrix_identity": "matrix",
    "model2_d3d9_cpu_up_matrix_content": "content",
    "model2_d3d9_cpu_up_geometry_command": "geometry",
    "model2_d3d9_cpu_shader_matrix_identity": "shader_matrix",
    "model2_d3d9_cpu_shader_matrix_content": "shader_content",
    "model2_d3d9_cpu_shader_geometry_command": "shader_geometry",
}

def number(value):
    n = int(value, 10)
    if not 0 <= n <= UINT64:
        raise ValueError("invalid unsigned original source evidence")
    return n

def halves(value):
    return (value >> 32, value & 0xffffffff)

def float_pair(word):
    return struct.unpack(">ff", word.to_bytes(8, "big"))

def shader_profile_candidate(rec):
    """Return a private candidate identity, never authorize a world pass."""
    lo = rec.get("shader_digest_lo")
    hi = rec.get("shader_digest_hi")
    fit = rec.get("projection_fit")
    quality = rec.get("projection_quality")
    if (rec.get("kind") != "shader_decl" or rec.get("family") not in (1, 2, 3, 4) or
            rec.get("stride") != 32 or not all((lo, hi, fit, quality))):
        return None
    if lo[2] not in (1, 2, 3) or hi[2] != 0 or fit[0] != rec["join"][2]:
        return None
    if quality[0] != rec["fit_population"][0] or quality[2] != 0:
        return None
    cx, cy = float_pair(fit[1])
    sx, sy = float_pair(fit[2])
    rms, depth = float_pair(quality[1])
    if (not all(math.isfinite(v) for v in (cx, cy, sx, sy, rms, depth)) or
            not sx or not sy or rms < 0 or depth not in (-1., 1.)):
        return None
    digest = b"".join(w.to_bytes(8, "little") for w in (*lo[:2], *hi[:2])).hex()
    if not int(digest, 16):
        return None
    return (rec["family"], rec["caller"], fit[0], rec["shader_geometry"][0], digest,
            1 if sx > 0 else -1, -1 if sy > 0 else 1,
            -1 if depth > 0 else 1)

def main_depth_source(flags):
    # Matches strict original main backbuffer + full viewport + compatible Z
    # source semantics. This is NOT a gameplay-world classifier.
    if flags & ~0x3fff or (flags & ~0x3100) != 0x0efd:
        return False
    if flags & 0x100:
        return (flags & 0x3000) == 0x3000
    return (flags & 0x3000) == 0

def camera_joined(rec, frame):
    if rec.get("kind") not in ("projected_xyzrhw", "shader_decl"):
        return False
    shader = rec["kind"] == "shader_decl"
    join = rec.get("join")
    matrix = rec.get("shader_matrix" if shader else "matrix")
    content = rec.get("shader_content" if shader else "content")
    geometry = rec.get("shader_geometry" if shader else "geometry")
    context = rec.get("context")
    if not all((join, matrix, content, geometry, context)):
        return False
    inspected, complete = halves(join[0])
    partial, ambiguous = halves(join[1])
    cpu = join[2]
    mat, mat_mixed, mat_cpu = matrix
    fp, fp_mixed, fp_mat = content
    command, command_mixed, command_fp = geometry
    ctx_frame, flags, wh = context
    width, height = halves(wh)
    return (
        2 <= inspected <= 8 and complete == inspected and
        partial == ambiguous == 0 and
        0 < cpu <= 0xffffffff and
        0 < mat <= 0xffffffff and mat_mixed == 0 and mat_cpu == cpu and
        0 < fp <= 0xffffffff and fp_mixed == 0 and fp_mat == mat and
        0 < command <= 0xffffffff and command_mixed == 0 and command_fp == fp and
        ctx_frame == frame and 0 < width <= 16384 and 0 < height <= 16384 and
        main_depth_source(flags)
    )

def audit_csv(path):
    counts = Counter()
    examples = []
    shader_frames = defaultdict(set)
    depth_frames = defaultdict(dict)
    optical_frames = defaultdict(dict)
    caller_frames = defaultdict(set)
    caller_ordinals = defaultdict(set)
    phase_owner = {}
    records = {}
    pending = defaultdict(set)
    observed_present_frame = 0
    last_original_present_frame = 0
    failed_original_scene_frames = set()
    failed_original_draw_frames = set()
    failed_original_clear_frames = set()
    failed_original_surface_frames = set()

    def record(witness):
        if not witness or witness > UINT64:
            raise ValueError("invalid original UP witness ID")
        if witness not in records and len(records) >= MAX_PENDING:
            raise ValueError("original UP witness capacity exceeded")
        return records.setdefault(witness, {})

    def once(rec, key, value, witness):
        if key in rec:
            if rec[key] != value:
                raise ValueError(f"conflicting original UP {key} witness {witness}")
            return
        rec[key] = value

    def finish(witness, present_hresult=None, physical_sample_count=0):
        rec = records.pop(witness, None)
        if rec is None or ("kind" not in rec and "result" not in rec):
            return  # Shared VB source-context metadata is not original UP.
        genuine_unique_population = unique_fit_population(rec)
        if genuine_unique_population:
            counts["original_up_unique_fit_population_witness"] += 1
        result = rec.get("result")
        if result is None:
            status = "original_draw_result_missing"
            frame = rec.get("source_frame", 0)
            family = rec.get("family", 0)
            caller = rec.get("caller", 0)
            draw_hresult = None
        else:
            draw_hresult, result_caller, frame, family = result
            caller = rec.get("caller", 0)
            kind = rec.get("kind")
            fvf_data = rec.get("fvf")
            phase = rec.get("draw_phase")
            scene = rec.get("scene_phase")
            scene_matches = (scene is None or
                             (scene[0] == frame and
                              0 <= scene[1] <= 100_000 and
                              scene[2] in (0, 1)))
            phase_matches = (
                phase is not None and phase[0] == frame and
                0 < phase[1] <= 10_000_000 and
                halves(phase[2]) == (result_caller, family)
            )
            source_layout_matches = (
                kind == "shader_decl" or
                (fvf_data is not None and rec.get("stride") == fvf_data[1] and
                 (fvf_data[0] & 0x0e) == (
                     0x02 if kind == "fixed_xyz" else 0x04) and
                 (kind != "fixed_xyz" or
                  rec.get("source_fvf") == fvf_data[0]))
            )
            if (rec.get("source_frame") != frame or
                rec.get("family") != family or caller != result_caller or
                not caller or family not in ((1, 2, 3, 4) if kind == "shader_decl" else (3, 4)) or
                not source_layout_matches or
                (phase is not None and not phase_matches) or
                not scene_matches or
                (rec.get("fixed_function_lineage") is not None and
                 rec["fixed_function_lineage"][0] != frame) or
                (rec.get("texture_upload_lineage") is not None and
                 rec["texture_upload_lineage"][0] != frame) or
                (rec.get("texture_shape_lineage") is not None and
                 rec["texture_shape_lineage"][0] != frame) or
                (rec.get("gpu_surface_lineage") is not None and
                 rec["gpu_surface_lineage"][0] != frame) or
                (rec.get("palette_lineage") is not None and
                 rec["palette_lineage"][0] != frame) or
                (rec.get("raster_mode_lineage") is not None and
                 rec["raster_mode_lineage"][0] != frame)):
                status = "source_identity_or_frame_mismatch"
            elif draw_hresult & 0x80000000:
                status = "original_draw_failed"
            elif present_hresult is None:
                status = "physical_original_present_missing"
            elif present_hresult & 0x80000000:
                status = "physical_original_present_failed"
            elif physical_sample_count == 0:
                status = "physical_original_present_invalid"
            elif frame in failed_original_clear_frames:
                status = "original_clear_failed"
            elif frame in failed_original_surface_frames:
                status = "original_surface_failed"
            elif frame in failed_original_scene_frames:
                status = "original_scene_transition_failed"
            elif frame in failed_original_draw_frames:
                # An UNSAMPLED original Draw can fail after a different
                # witnessed Draw succeeded. Never certify that whole Present.
                status = "other_original_draw_failed"
            else:
                status = "original_source_draw_and_present_succeeded"
        counts[status] += 1
        kind = rec.get("kind", "unknown_source")
        counts["source_kind_" + kind] += 1
        if status == "original_source_draw_and_present_succeeded":
            if rec.get("texture_upload_lineage") is not None:
                counts["original_texture_upload_lineage_witness"] += 1
            if rec.get("texture_shape_lineage") is not None:
                counts["original_texture_shape_lineage_witness"] += 1
            if rec.get("gpu_surface_lineage") is not None:
                counts["original_gpu_surface_lineage_witness"] += 1
            if rec.get("palette_lineage") is not None:
                counts["original_palette_lineage_witness"] += 1
            if rec.get("fixed_function_lineage") is not None:
                counts["original_fixed_function_lineage_witness"] += 1
            if rec.get("raster_mode_lineage") is not None:
                counts["original_raster_mode_lineage_witness"] += 1
            if rec.get("scene_phase") is None:
                counts["original_scene_phase_missing"] += 1
            elif rec["scene_phase"][2] != 1 or rec["scene_phase"][1] == 0:
                counts["original_scene_phase_inactive"] += 1
            else:
                counts["original_scene_phase_attested"] += 1
            if rec.get("draw_phase") is None:
                counts["physical_draw_phase_missing"] += 1
            else:
                counts["physical_draw_phase_authenticated"] += 1
            # Historical logs are readable, but without an original phase
            # witness cannot enter the phase-attested CPU camera shortlist.
            if (rec.get("draw_phase") is not None and
                    rec.get("scene_phase") is not None and
                    rec["scene_phase"][0] == frame and
                    rec["scene_phase"][1] > 0 and
                    rec["scene_phase"][2] == 1 and
                    camera_joined(rec, frame)):
                counts["same_witness_cpu_camera_present_candidate"] += 1
                if genuine_unique_population:
                    counts["same_witness_unique_cpu_camera_present_candidate"] += 1
                    candidate = shader_profile_candidate(rec)
                    if candidate is not None:
                        if candidate not in shader_frames and len(shader_frames) >= MAX_CALLERS:
                            raise ValueError("original shader candidate capacity exceeded")
                        shader_frames[candidate].add(frame)
                        cx, cy = float_pair(rec["projection_fit"][1])
                        sx, sy = float_pair(rec["projection_fit"][2])
                        width, height = halves(rec["context"][2])
                        sample = (cx / width, cy / height, sx / width, sy / height,
                                  rec["fit_population"][0])
                        # Independently presented frames, not repeated polygons.
                        optics = optical_frames[candidate]
                        if frame in optics:
                            old = optics[frame]
                            if old is not None and (abs(sample[0] - old[0]) > .002 or
                                    abs(sample[1] - old[1]) > .002 or
                                    abs(sample[2] / old[2] - 1) > .01 or
                                    abs(sample[3] / old[3] - 1) > .01):
                                optics[frame] = None
                        elif len(optics) < 128:
                            optics[frame] = sample
                        depth = rec.get("clip_depth_fit")
                        if depth is not None and depth[2] == rec["fit_population"][1]:
                            near, far = float_pair(depth[0])
                            scale, rms = float_pair(depth[1])
                            if (all(math.isfinite(v) for v in (near, far, scale, rms)) and
                                    0 < near < far and scale > 0 and 0 <= rms <= 1e-5):
                                # Preserve a bounded independent-frame population;
                                # contradictory fits in one frame cannot vote twice.
                                values = depth_frames[candidate]
                                if frame in values:
                                    old = values[frame]
                                    if old is not None and (abs(near / old[0] - 1) > .03 or
                                            abs(far / old[1] - 1) > .1):
                                        values[frame] = None
                                elif len(values) < 128:
                                    values[frame] = (near, far)
                key = (kind, family, caller)
                if key not in caller_frames and len(caller_frames) >= MAX_CALLERS:
                    raise ValueError("original UP caller capacity exceeded")
                caller_frames[key].add(frame)
                caller_ordinals[key].add(rec["draw_phase"][1])
        if len(examples) < 48:
            examples.append({
                "source_witness": witness,
                "original_present_frame": frame,
                "original_draw_ordinal": (
                    rec["draw_phase"][1] if rec.get("draw_phase") and
                    result is not None and
                    rec["draw_phase"][0] == frame else None),
                "original_scene_ordinal": (
                    rec["scene_phase"][1] if rec.get("scene_phase") and
                    result is not None and
                    rec["scene_phase"][0] == frame and
                    rec["scene_phase"][2] == 1 else None),
                "original_draw_family": family,
                "original_gpu_caller_rva_hex": f"0x{caller:08x}",
                "source_kind": kind,
                "result": status,
                "original_draw_hresult_hex": (
                    f"0x{draw_hresult:08x}" if draw_hresult is not None else None),
                "original_present_hresult_hex": (
                    f"0x{present_hresult:08x}" if present_hresult is not None else None),
                "world_pass_proof": "NOT_ESTABLISHED",
            })

    with Path(path).open("r", encoding="utf-8-sig", newline="") as handle:
        reader = csv.DictReader(handle)
        if not reader.fieldnames or not FIELDS.issubset(reader.fieldnames):
            raise ValueError("not an original Model2VR probe CSV")
        for row_no, row in enumerate(reader, 1):
            if row_no > MAX_ROWS:
                raise ValueError("original UP result CSV row limit exceeded")
            event = row["event"]
            if event not in (set(UP_TYPES) | set(JOINS) |
                             set(POPULATIONS) | set(META) | {
                "project_original_source_gap",
                "model2_d3d9_up_original_result",
                "model2_d3d9_vb_original_result",
                "model2_d3d9_original_present_result",
                "model2_d3d9_original_scene_failed",
                "model2_d3d9_original_draw_failed",
                "model2_d3d9_original_clear_failed",
                "model2_d3d9_original_surface_failed",
                "model2_d3d9_original_lineage_drift",
                "model2_d3d9_original_stateblock_mutation",
                "model2_d3d9_original_instancing_unsupported",
                "model2_d3d9_original_instancing_active",
                "model2_d3d9_original_texture_upload_rejected",
                "model2_d3d9_original_gpu_surface_mutation_rejected",
                "model2_d3d9_original_swap_chain_source_rejected",
                "model2_d3d9_original_query_source_rejected",
                "model2_d3d9_original_validation_rejected",
                "model2_d3d9_original_residency_rejected",
                "model2_d3d9_original_resource_residency_phase",
                "model2_d3d9_original_resource_private_data_phase",
                "model2_d3d9_original_presentation_control_rejected",
                "model2_d3d9_original_buffer_mutation_rejected",
                "model2_d3d9_original_buffer_hook_unobserved",
                "model2_d3d9_original_palette_mutation_rejected",
                "model2_d3d9_original_raster_mode_unsupported",
                "model2_d3d9_original_unmirrored_geometry",
            }):
                continue
            try:
                a0, a1, a2, a3 = (number(row[k]) for k in ("a0", "a1", "a2", "a3"))
            except (ValueError, TypeError) as exc:
                raise ValueError(f"malformed original UP outcome row {row_no}") from exc
            if event == "project_original_source_gap":
                # Genuine x86 ProjectVertexToScreen pre/post call produced
                # an explicit pointer-free rejection BEFORE its camera
                # source could reach the verified Win64 stereo eye path.
                # a0 is the caller RVA, NOT a Draw witness ID; a1 is a
                # 4-bit mask. Missing caller (bit 1) may have RVA zero;
                # bit 8 means real Present/Reset crossed CPU call entry/exit.
                if (a0 > 0xffffffff or not 1 <= a1 <= 15 or
                        (a0==0 and not a1&1) or a2 or a3):
                    raise ValueError("invalid original CPU projector source gap")
                counts["original_cpu_projector_source_untrusted"] += 1
                if a1&1:
                    counts["original_cpu_projector_missing_caller"] += 1
                if a1&2:
                    counts["original_cpu_projector_matrix_untrusted"] += 1
                if a1&4:
                    counts["original_cpu_projector_command_untrusted"] += 1
                if a1&8:
                    counts["original_cpu_projector_epoch_untrusted"] += 1
                continue
            if event == "model2_d3d9_original_draw_failed":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    a1 not in (1, 2, 3, 4) or
                    a2 > 0xffffffff or (a2 & 0x80000000) == 0 or
                    not 0 < a3 <= 0xffffffff):
                    raise ValueError("invalid original Draw failure")
                if len(failed_original_draw_frames) >= MAX_PENDING and (
                        a0 not in failed_original_draw_frames):
                    raise ValueError("original Draw failure capacity exceeded")
                failed_original_draw_frames.add(a0)
                continue
            if event == "model2_d3d9_original_instancing_active":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    not 0 < a1 <= 0xffffffff or a2!=0 or a3!=0):
                    raise ValueError("invalid original active instancing source")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                    a0 not in failed_original_surface_frames):
                    raise ValueError("active instancing capacity exceeded")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_instancing_unsupported":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    not 0 <= a1 <= 0xffffffff or
                    not 0 < a2 <= 0xffffffff or
                    not 0 <= a3 <= 0xffffffff or a3 == 1):
                    raise ValueError("invalid original instancing source")
                if len(failed_original_surface_frames) >= MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original instancing capacity exceeded")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_stateblock_mutation":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    a1 not in (1, 2) or
                    not 0 < a2 <= 0xffffffff or
                    not 0 <= a3 <= 0xffffffff):
                    raise ValueError("invalid original stateblock mutation")
                if len(failed_original_surface_frames) >= MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original stateblock mutation capacity exceeded")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_unmirrored_geometry":
                method, ordinal = halves(a2)
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    method not in (1,2,3,4,5) or
                    ordinal > 10_000_000 or a3 > 0xffffffff or
                    (method == 5 and (a1 != 0 or ordinal != 0 or a3 != 0)) or
                    (method != 5 and not 0 < a1 <= 0xffffffff) or
                    (method in (1,2) and ordinal == 0)):
                    raise ValueError("invalid original unmirrored geometry rejection")
                failed_original_surface_frames.add(a0)
                if len(failed_original_surface_frames) > MAX_PENDING:
                    raise ValueError("unmirrored geometry rejection capacity")
                continue
            if event == "model2_d3d9_original_raster_mode_unsupported":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or a1 not in (1,2,3) or
                    a2 > 0xffffffff or a3 != 0):
                    raise ValueError("invalid original raster mode rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original raster mode capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_palette_mutation_rejected":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    not 0 < a1 <= 0xffffffff or
                    a2 > 10_000_000 or a3 not in (1,2)):
                    raise ValueError("invalid original palette mutation rejection")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_presentation_control_rejected":
                if (not 0 < a0 <= 0xffffffff or a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 > 10000000 or a3 not in (1,2,3,4,5,6,7,8,9)
                    or (a3 in (1,2,6,7,8) and a1 == 0)
                    or (a3 in (3,4,5,9) and (a1 != 0 or a2 != 0))):
                    raise ValueError("invalid original presentation control rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                    a0 not in failed_original_surface_frames):
                    raise ValueError("original presentation control capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event in ("model2_d3d9_original_resource_residency_phase",
                         "model2_d3d9_original_resource_private_data_phase"):
                label=("original resource residency phase" if event.endswith(
                    "residency_phase") else "original resource private data phase")
                if (not 0 < a0 <= 0xffffffff or a0 <= observed_present_frame or
                    not 0 < a1 <= 0xffffffff or a2 > 10000000 or a3 not in (1,2)):
                    raise ValueError(f"invalid {label}")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError(f"{label} capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_residency_rejected":
                if (not 0 < a0 <= 0xffffffff or a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 > 10000000 or a3 not in (1,2,3) or
                    (a3 == 1 and a1 == 0) or
                    (a3 in (2,3) and (a1 != 0 or a2 != 0))):
                    raise ValueError("invalid original residency source rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original residency source capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_validation_rejected":
                if (not 0 < a0 <= 0xffffffff or a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 > 10000000 or
                    a3 not in (1,2,3,4,5) or
                    (a3 in (1,2,3) and a1 == 0) or
                    (a3 in (4,5) and (a1 != 0 or a2 != 0))):
                    raise ValueError("invalid original ValidateDevice source rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original ValidateDevice source capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_query_source_rejected":
                if (not 0 < a0 <= 0xffffffff or a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 > 10000000 or a3 not in (1,2,3) or
                    (a3 in (1,2) and a1 == 0) or
                    (a3 == 3 and (a1 != 0 or a2 != 0))):
                    raise ValueError("invalid original Query source rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original Query source capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_swap_chain_source_rejected":
                if (not 0 < a0 <= 0xffffffff or a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 not in (1,2,3) or a3 != 0 or
                    (a2 in (1,3) and a1 == 0)):
                    raise ValueError("invalid original SwapChain rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                    a0 not in failed_original_surface_frames):
                    raise ValueError("original SwapChain rejection capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_gpu_surface_mutation_rejected":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    not 0 < a1 <= 0xffffffff or
                    a2 > 10_000_000 or a3 not in (1,2,3,4)):
                    raise ValueError("invalid original GPU Surface mutation rejection")
                if len(failed_original_surface_frames) >= MAX_PENDING and (
                    a0 not in failed_original_surface_frames):
                    raise ValueError("original GPU Surface mutation capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_texture_upload_rejected":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    not 0 < a1 <= 0xffffffff or
                    a2 > 10_000_000 or a3 != 0):
                    raise ValueError("invalid original texture upload rejection")
                if len(failed_original_surface_frames)>=MAX_PENDING and (
                    a0 not in failed_original_surface_frames):
                    raise ValueError("original texture upload capacity")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_buffer_mutation_rejected":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    not 0 < a1 <= 0xffffffff or
                    a2 > 10_000_000 or a3 not in (1,2)):
                    raise ValueError("invalid original buffer mutation")
                failed_original_surface_frames.add(a0)
                if len(failed_original_surface_frames)>MAX_PENDING:
                    raise ValueError("original buffer mutation capacity")
                continue
            if event == "model2_d3d9_original_buffer_hook_unobserved":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 not in (0,1,2) or a3 != 0 or
                    (a2 == 0 and a1 != 0) or (a2 != 0 and a1 == 0)):
                    raise ValueError("invalid original buffer hook coverage")
                failed_original_surface_frames.add(a0)
                if len(failed_original_surface_frames)>MAX_PENDING:
                    raise ValueError("original buffer hook coverage capacity")
                continue
            if event in ("model2_d3d9_original_surface_failed",
                          "model2_d3d9_original_lineage_drift"):
                if event == "model2_d3d9_original_lineage_drift":
                    valid = (0 < a0 <= 0xffffffff and
                             a0 > observed_present_frame and
                             1 <= a1 <= 4 and 0 < a2 <= 0xffffffff and
                             0 < a3 <= 10000000)
                else:
                    valid = (0 < a0 <= 0xffffffff and
                             a0 > observed_present_frame and
                             1 <= a1 <= 70 and a2 <= 0xffffffff and
                             (a2 & 0x80000000) != 0 and
                             0 < a3 <= 0xffffffff)
                if not valid:
                    raise ValueError("invalid original surface failure")
                if len(failed_original_surface_frames) >= MAX_PENDING and (
                        a0 not in failed_original_surface_frames):
                    raise ValueError("original surface failure capacity exceeded")
                failed_original_surface_frames.add(a0)
                continue
            if event == "model2_d3d9_original_clear_failed":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    a1 > 0xffffffff or a2 > 0xffffffff or
                    (a2 & 0x80000000) == 0 or
                    not 0 < a3 <= 0xffffffff):
                    raise ValueError("invalid original Clear failure")
                if len(failed_original_clear_frames) >= MAX_PENDING and (
                        a0 not in failed_original_clear_frames):
                    raise ValueError("original Clear failure capacity exceeded")
                failed_original_clear_frames.add(a0)
                continue
            if event == "model2_d3d9_original_scene_failed":
                if (not 0 < a0 <= 0xffffffff or
                    a0 <= observed_present_frame or
                    a1 not in (1, 2) or
                    a2 > 0xffffffff or (a2 & 0x80000000) == 0 or
                    not 0 < a3 <= 0xffffffff):
                    raise ValueError("invalid original scene failure")
                if len(failed_original_scene_frames) >= MAX_PENDING and (
                        a0 not in failed_original_scene_frames):
                    raise ValueError("original scene failure capacity exceeded")
                failed_original_scene_frames.add(a0)
                continue
            if event == "model2_d3d9_original_present_result":
                frame = a0
                if (not frame or frame > 0xffffffff or a1 > 0xffffffff or
                    not a2 or a2 > MAX_PENDING or a3 != 0 or
                    frame <= last_original_present_frame):
                    raise ValueError("invalid/duplicate physical original Present")
                last_original_present_frame = frame
                # Bounded uniqueness: no old frame can lend an ordinal
                # to a newer physical original Present.
                phase_owner = {key: owner for key, owner in phase_owner.items()
                               if key[0] > frame}
                # Drain only source records tagged for the physical boundary.
                # A missing old Present cannot silently acquire a newer
                # successful result, even when the caller is identical.
                for earlier in sorted(key for key in pending if key <= frame):
                    ids = pending.pop(earlier)
                    if earlier == frame and len(ids) > a2:
                        raise ValueError("more UP results than original Draw samples")
                    for witness in ids:
                        finish(witness, a1 if earlier == frame else None,
                               a2 if earlier == frame else 0)
                observed_present_frame = frame
                failed_original_scene_frames = {
                    f for f in failed_original_scene_frames if f > frame}
                failed_original_draw_frames = {
                    f for f in failed_original_draw_frames if f > frame}
                failed_original_clear_frames = {
                    f for f in failed_original_clear_frames if f > frame}
                failed_original_surface_frames = {
                    f for f in failed_original_surface_frames if f > frame}
                # Source-context is emitted by VB too. Never carry those
                # unidentified non-UP snapshots across physical Presents.
                for witness, rec in list(records.items()):
                    if "kind" not in rec and "result" not in rec:
                        del records[witness]
                continue
            rec = record(a0)
            if event in UP_TYPES:
                kind = UP_TYPES[event]
                if "kind" in rec and rec["kind"] != kind:
                    raise ValueError("source witness reused across UP families")
                rec["kind"] = kind
                if kind == "projected_xyzrhw":
                    frame, caller = a1, a2
                    family, stride = halves(a3)
                    once(rec, "source_frame", frame, a0)
                elif kind == "fixed_xyz":
                    caller, family_stride = a1, a3
                    family, stride = halves(family_stride)
                    # frame is pinned by same-witness original FVF record.
                else:
                    caller = a1
                    family, stride = halves(a2)
                valid_families = (1, 2) if event == "model2_d3d9_shader_buffer_layout" else (3, 4)
                if (caller > 0xffffffff or family not in valid_families or
                    stride > 65536):
                    raise ValueError("invalid original UP caller/family")
                once(rec, "caller", caller, a0)
                once(rec, "family", family, a0)
                once(rec, "stride", stride, a0)
                if kind == "fixed_xyz":
                    once(rec, "source_fvf", a2, a0)
                continue
            if event in ("model2_d3d9_up_original_result", "model2_d3d9_vb_original_result"):
                if event == "model2_d3d9_vb_original_result" and rec.get("kind") != "shader_decl":
                    continue
                frame, family = halves(a3)
                valid_families = (1, 2) if event == "model2_d3d9_vb_original_result" else (3, 4)
                if (not frame or frame > 0xffffffff or family not in valid_families or
                    a1 > 0xffffffff or a2 > 0xffffffff or
                    frame <= observed_present_frame or "result" in rec):
                    raise ValueError("invalid/duplicate original UP Draw result")
                rec["result"] = (a1, a2, frame, family)
                pending[frame].add(a0)
                continue
            if event in JOINS:
                if rec.get("kind") == JOINS[event]:
                    once(rec, "join", (a1, a2, a3), a0)
                continue
            if event in POPULATIONS:
                kind, field = POPULATIONS[event]
                if rec.get("kind") != kind or field in rec:
                    raise ValueError("duplicate or foreign original UP fit population")
                rec[field] = (a1, a2, a3)
                continue
            if event in META:
                key = META[event]
                if key == "scene_phase":
                    # Only an actual successful original BeginScene can
                    # provide an active scene; inactive remains diagnostic.
                    if (not a1 or a1 > 0xffffffff or
                        a2 > 100_000 or a3 not in (0, 1) or
                        (a3 == 1 and a2 == 0) or
                        a1 <= observed_present_frame):
                        raise ValueError("invalid original D3D9 scene phase")
                    once(rec, key, (a1, a2, a3), a0)
                elif key == "texture_upload_lineage":
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        a2 > 1_000_000 or a3 > 1_000_000 or key in rec):
                        raise ValueError("invalid original UP texture upload lineage")
                    once(rec,key,(a1,a2,a3),a0)
                elif key == "gpu_surface_lineage":
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        a2 > 1_000_000 or a3 != 0 or key in rec or
                        (rec.get("source_frame") is not None and
                         rec["source_frame"] != a1)):
                        raise ValueError("invalid original UP GPU Surface lineage")
                    once(rec,key,(a1,a2,a3),a0)
                elif key == "texture_shape_lineage":
                    revisions = halves(a2)
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        any(n > 1_000_000 for n in revisions) or
                        a3 != 0 or key in rec):
                        raise ValueError("invalid original UP cube/volume texture lineage")
                    once(rec,key,(a1,a2,a3),a0)
                elif key == "palette_lineage":
                    revs = halves(a2)
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        any(n > 1_000_000 for n in revs) or
                        a3 != 0 or key in rec):
                        raise ValueError("invalid original UP palette lineage")
                    once(rec,key,(a1,a2,a3),a0)
                elif key == "buffer_content_lineage":
                    revisions = halves(a2)
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        any(n > 1_000_000 for n in revisions) or a3 != 0 or
                        key in rec):
                        raise ValueError("invalid original UP buffer content lineage")
                    once(rec,key,(a1,a2,a3),a0)
                elif key == "raster_mode_lineage":
                    revisions = halves(a2) + (a3,)
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        any(n > 1_000_000 for n in revisions) or key in rec):
                        raise ValueError("invalid original UP raster-mode lineage")
                    once(rec,key,(a1,a2,a3),a0)
                elif key == "fixed_function_lineage":
                    # Private source diagnosis only; never World3D authority.
                    revs = halves(a2) + halves(a3)
                    if (not 0 < a1 <= 0xffffffff or
                        a1 <= observed_present_frame or
                        any(n > 1_000_000 for n in revs) or
                        key in rec):
                        raise ValueError("invalid original UP fixed-function lineage")
                    once(rec, key, (a1, a2, a3), a0)
                elif key == "draw_phase":
                    if (not a1 or a1 > 0xffffffff or
                        not 0 < a2 <= 10_000_000 or
                        halves(a3)[1] not in (1, 2, 3, 4) or
                        a1 <= observed_present_frame):
                        raise ValueError("invalid original Draw phase")
                    prior = phase_owner.setdefault((a1, a2), a0)
                    if prior != a0:
                        raise ValueError("duplicate original Draw phase")
                    once(rec, key, (a1, a2, a3), a0)
                elif key == "fvf":
                    once(rec, "fvf", (a1, a2), a0)
                    if rec.get("kind") == "fixed_xyz":
                        once(rec, "source_frame", a3, a0)
                    else:
                        rec.setdefault("source_frame", a3)
                elif key == "layout_frame":
                    once(rec, "source_frame", a1, a0)
                    if "caller" in rec and rec["caller"] != a2:
                        raise ValueError("original shader-UP frame caller mismatch")
                else:
                    once(rec, key, (a1, a2, a3), a0)
    for frame in sorted(pending):
        for witness in pending[frame]:
            finish(witness)
    # Metadata from incomplete aborted original Draws remains unproven.
    for witness in list(records):
        finish(witness)
    return {
        "schema": 1,
        "source_kind": "authentic_original_up_draw_and_physical_present_outcome",
        "world_pass_proof": "NOT_ESTABLISHED",
        "adapter_auto_enable": False,
        "camera_axes_and_meters_per_unit": "NOT_CALIBRATED",
        "hmd_runtime_validation": "UNTESTED",
        "counts": dict(sorted(counts.items())),
        "physically_presented_same_witness_camera_callers": [
            {
                "original_source_kind": kind,
                "original_draw_family": family,
                "original_gpu_draw_caller_rva_hex": f"0x{caller:08x}",
                "distinct_original_present_frames": len(frames),
                "first_original_draw_ordinal": min(caller_ordinals[(kind, family, caller)]),
                "last_original_draw_ordinal": max(caller_ordinals[(kind, family, caller)]),
                "world_pass_authorized": False,
            }
            for (kind, family, caller), frames in sorted(caller_frames.items())
        ],
        "shader_profile_candidates": [
            {"original_draw_family": key[0], "caller_rva": key[1], "projector_rva": key[2],
             "geometry_command": key[3], "vertex_shader_sha256": key[4],
             "view_to_xr_diagonal_candidate": list(key[5:]),
             "distinct_original_present_frames": len(frames),
             "clip_depth_fit_frames": [list(v) for v in depth_frames[key].values() if v is not None],
             "clip_depth_fit_conflicts": sum(v is None for v in depth_frames[key].values()),
             "optical_fit_frames": [list(v) for v in optical_frames[key].values() if v is not None],
             "optical_fit_conflicts": sum(v is None for v in optical_frames[key].values()),
             "world_pass_authorized": False}
            for key, frames in sorted(shader_frames.items())
        ],
        "examples": examples,
    }

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path, help="PRIVATE original Daytona probe CSV")
    parser.add_argument("--output", type=Path, help="PRIVATE JSON output destination")
    args = parser.parse_args()
    report = json.dumps(audit_csv(args.csv), indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_text(report, encoding="utf-8")
    else:
        print(report, end="")

if __name__ == "__main__":
    main()
