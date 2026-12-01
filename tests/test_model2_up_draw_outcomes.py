"""Genuine original UP and physical Present outcome cross-correlation tests."""
import csv
import tempfile
import unittest
from pathlib import Path
from tools.model2_up_draw_outcomes import audit_csv, main_depth_source

def pack(high, low):
    return (high << 32) | low

def event(name, witness, a1, a2, a3):
    return (name, witness, a1, a2, a3)

class OriginalUPPhysicalOutcomeTest(unittest.TestCase):
    def report(self, events):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "private_source.csv"
            with path.open("w", newline="", encoding="utf-8") as handle:
                writer = csv.writer(handle)
                writer.writerow(["seq", "qpc", "thread", "event",
                                 "a0", "a1", "a2", "a3"])
                for index, row in enumerate(events, 1):
                    writer.writerow([index, index * 100, 7, *row])
            return audit_csv(path)

    def projected(self, witness=21, frame=7, caller=0x4321):
        return [
            event("model2_d3d9_source_pass_context", witness,
                  frame, 0xEFD, pack(640, 480)),
            event("model2_d3d9_up_source_fvf", witness,
                  0x144, 24, frame),
            event("model2_d3d9_up_meta", witness,
                  frame, caller, pack(3, 24)),
            event("model2_d3d9_cpu_up_join_batch", witness,
                  pack(2, 2), pack(0, 0), 0xABCD),
            event("model2_d3d9_cpu_up_matrix_identity", witness,
                  0x1008, 0, 0xABCD),
            event("model2_d3d9_cpu_up_matrix_content", witness,
                  0x12345678, 0, 0x1008),
            event("model2_d3d9_cpu_up_geometry_command", witness,
                  0x120, 0, 0x12345678),
            event("model2_d3d9_source_scene_phase", witness,
                  frame, 1, 1),
            event("model2_d3d9_source_draw_phase", witness,
                  frame, 12, pack(caller, 3)),
            event("model2_d3d9_up_original_result", witness,
                  0, caller, pack(frame, 3)),
        ]

    def test_private_original_cpu_projector_missing_source_is_not_a_world_camera(self):
        # These are genuine original x86 projector *rejections*, never a
        # replacement physical source Draw witness or auto-world proof.
        log=[
            event("project_original_source_gap",0x1234,2,0,0),
            event("project_original_source_gap",0x1234,4,0,0),
            event("project_original_source_gap",0,7,0,0),
            event("project_original_source_gap",0x1234,8,0,0),
            event("project_original_source_gap",0x1234,14,0,0),
        ]
        outcome=self.report(log)
        self.assertEqual(outcome["counts"][
            "original_cpu_projector_source_untrusted"],5)
        self.assertEqual(outcome["counts"][
            "original_cpu_projector_matrix_untrusted"],3)
        self.assertEqual(outcome["counts"][
            "original_cpu_projector_command_untrusted"],3)
        self.assertEqual(outcome["counts"][
            "original_cpu_projector_missing_caller"],1)
        self.assertEqual(outcome["counts"][
            "original_cpu_projector_epoch_untrusted"],2)
        self.assertEqual(outcome["world_pass_proof"],"NOT_ESTABLISHED")
        self.assertNotIn("same_witness_cpu_camera_present_candidate",
                         outcome["counts"])
        for caller,mask,reserved1,reserved2 in (
                (0x1234,0,0,0),(0x1234,16,0,0),
                (0,4,0,0),(0x100000000,2,0,0),
                (0x1234,2,1,0),(0x1234,2,0,1)):
            with self.subTest(caller=caller,mask=mask):
                with self.assertRaisesRegex(
                        ValueError,"invalid original CPU projector source gap"):
                    self.report([event("project_original_source_gap",
                                       caller,mask,reserved1,reserved2)])

    def test_original_up_unique_optical_fit_carries_true_eye_expansion(self):
        base=self.projected()
        old=self.report(base+[
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(old["counts"]["same_witness_cpu_camera_present_candidate"],1)
        self.assertNotIn("same_witness_unique_cpu_camera_present_candidate",
                         old["counts"])
        source=event("model2_d3d9_cpu_up_source_cardinality",21,6,0,0)
        optical=event("model2_d3d9_cpu_up_fit_population",21,6,6,0)
        actual=self.report(base+[source,optical,
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(actual["counts"]["original_up_unique_fit_population_witness"],1)
        self.assertEqual(actual["counts"]["same_witness_unique_cpu_camera_present_candidate"],1)
        for incorrect in ((6,6,1),(6,5,0),(5,6,0),(7,6,0)):
            with self.subTest(incorrect=incorrect):
                with self.assertRaisesRegex(
                        ValueError,"inconsistent original UP fit/eye"):
                    self.report(base+[source,
                        event("model2_d3d9_cpu_up_fit_population",21,*incorrect),
                        event("model2_d3d9_original_present_result",7,0,1,0)])
        # Four real fan triangles retain twelve expanded GPU vertices while
        # only six original CPU projector points enter camera least-squares.
        fan=[event("model2_d3d9_cpu_up_join_batch",21,
                   pack(4,4),pack(0,0),0xABCD)
             if row[0]=="model2_d3d9_cpu_up_join_batch" else row
             for row in base]
        fan_source=event("model2_d3d9_cpu_up_source_cardinality",21,6,6,0)
        fan_fit=event("model2_d3d9_cpu_up_fit_population",21,6,12,6)
        observed=self.report(fan+[fan_source,fan_fit,
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(observed["counts"]["same_witness_unique_cpu_camera_present_candidate"],1)
        with self.assertRaisesRegex(ValueError,"incomplete original UP fit"):
            self.report(base+[optical,
                event("model2_d3d9_original_present_result",7,0,1,0)])
        with self.assertRaisesRegex(ValueError,"duplicate or foreign original UP"):
            self.report(base+[source,optical,optical,
                event("model2_d3d9_original_present_result",7,0,1,0)])

    def test_original_validate_device_multi_pass_revokes_up_present(self):
        baseline=self.projected()+[
            event("model2_d3d9_original_present_result",7,0,1,0)]
        self.assertEqual(self.report(baseline)["counts"][
            "same_witness_cpu_camera_present_candidate"],1)
        for caller,ordinal,reason in (
                (0x4321,12,1),(0x4321,12,2),(0x4321,12,3),
                (0,0,4),(0,0,5)):
            report=self.report(self.projected()+[
                event("model2_d3d9_original_validation_rejected",
                      7,caller,ordinal,reason),
                event("model2_d3d9_original_present_result",7,0,1,0)])
            self.assertEqual(report["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             report["counts"])
        for bad in (
                (0,0x4321,12,1),(7,0,12,1),(7,0,12,2),
                (7,0,12,3),(7,0x4321,12,4),(7,0,1,5),
                (7,0x4321,10000001,2),(7,0,0,6)):
            with self.assertRaisesRegex(ValueError,"ValidateDevice source rejection"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_validation_rejected",*bad),
                    event("model2_d3d9_original_present_result",7,0,1,0)])

    def test_original_query_gpu_cpu_result_guards_same_up_present(self):
        base=self.projected()+[
            event("model2_d3d9_original_present_result",7,0,1,0)]
        self.assertEqual(self.report(base)["counts"][
            "same_witness_cpu_camera_present_candidate"],1)
        for caller,ordinal,reason in ((0x4321,12,1),(0x4321,12,2),(0,0,3)):
            rows=self.projected()+[
                event("model2_d3d9_original_query_source_rejected",
                      7,caller,ordinal,reason),
                event("model2_d3d9_original_present_result",7,0,1,0)]
            result=self.report(rows)
            self.assertEqual(result["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             result["counts"])
        for bad in ((0,0x4321,12,1),(7,0,12,1),(7,0,12,2),
                    (7,0x4321,12,3),(7,0,1,3),
                    (7,0x4321,10000001,2),(7,0x4321,0,4)):
            with self.assertRaisesRegex(ValueError,"Query source rejection"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_query_source_rejected",*bad),
                    event("model2_d3d9_original_present_result",7,0,1,0)])

    def test_real_gpu_surface_lineage_up_is_bounded_and_same_present(self):
        lineage=event("model2_d3d9_source_gpu_surface_lineage",21,7,9,0)
        good=self.report(self.projected()+[
            lineage,event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(good["counts"]["original_gpu_surface_lineage_witness"],1)
        self.assertEqual(good["counts"]["same_witness_cpu_camera_present_candidate"],1)
        for bad in ((0,9,0),(8,9,0),(7,1000001,0),(7,9,1)):
            events=self.projected()+[
                event("model2_d3d9_source_gpu_surface_lineage",21,*bad),
                event("model2_d3d9_original_present_result",7,0,1,0)]
            with self.assertRaisesRegex(ValueError,"GPU Surface"):
                self.report(events)
        with self.assertRaisesRegex(ValueError,"GPU Surface"):
            self.report(self.projected()+[lineage,lineage,
                event("model2_d3d9_original_present_result",7,0,1,0)])

    def test_real_original_display_dialog_gamma_fail_closed_up_present(self):
        baseline=self.projected()+[
            event("model2_d3d9_original_present_result",7,0,1,0)]
        self.assertEqual(self.report(baseline)["counts"][
            "same_witness_cpu_camera_present_candidate"],1)
        for caller,ordinal,method in ((0x4321,12,1),(0x4321,12,2),
                                      (0,0,3),(0,0,4),(0,0,5)):
            blocked=self.projected()+[
                event("model2_d3d9_original_presentation_control_rejected",
                      7,caller,ordinal,method),
                event("model2_d3d9_original_present_result",7,0,1,0)]
            got=self.report(blocked)
            self.assertEqual(got["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             got["counts"])
        for invalid in ((0,0x4321,12,1),(7,0,12,1),
                        (7,0x4321,10000001,2),(7,0x4321,12,5),
                        (7,0x4321,0,3),(7,0,1,4),(7,0x4321,0,5)):
            with self.assertRaisesRegex(ValueError,"presentation control rejection"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_presentation_control_rejected",
                          *invalid)])

    def test_alternate_swap_chain_present_revokes_real_up_join(self):
        baseline=self.projected()+[
            event("model2_d3d9_original_present_result",7,0,1,0)]
        self.assertEqual(self.report(baseline)["counts"][
            "same_witness_cpu_camera_present_candidate"],1)
        for caller,reason in ((0x4321,1),(0,2),(0x4321,2),(0x4321,3)):
            got=self.report(self.projected()+[
                event("model2_d3d9_original_swap_chain_source_rejected",
                      7,caller,reason,0),
                event("model2_d3d9_original_present_result",7,0,1,0)])
            self.assertEqual(got["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             got["counts"])
        for bad in ((0,0x4321,1,0),(7,0,1,0),
                    (7,0x4321,0,0),(7,0x4321,4,0),
                    (7,0x4321,1,1),(7,0,3,0)):
            with self.assertRaisesRegex(ValueError,"SwapChain rejection"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_swap_chain_source_rejected",
                          *bad)])

    def test_real_gpu_surface_mutation_rejects_stale_up_present(self):
        baseline=self.projected()+[
            event("model2_d3d9_original_present_result",7,0,1,0)]
        self.assertEqual(self.report(baseline)["counts"][
            "same_witness_cpu_camera_present_candidate"],1)
        for method in (1,2,3,4):
            rows=self.projected()+[
                event("model2_d3d9_original_gpu_surface_mutation_rejected",
                      7,0x4321,12,method),
                event("model2_d3d9_original_present_result",7,0,1,0)]
            got=self.report(rows)
            self.assertEqual(got["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             got["counts"])
        for invalid in ((0,0x4321,12,1),(7,0,12,1),
                        (7,0x4321,10000001,1),(7,0x4321,12,5)):
            with self.assertRaisesRegex(ValueError,"GPU Surface mutation"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_gpu_surface_mutation_rejected",
                          *invalid)])

    def test_unmirrored_patch_and_processed_vb_fail_closed_same_up_present(self):
        good=self.report(self.projected()+[
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(good["counts"]["same_witness_cpu_camera_present_candidate"],1)
        # Frame 7 is outside diagnostic cadence. Its unsafe original
        # patch method must still revoke the physical UP candidate.
        self.assertNotEqual(7%8,0)
        for method in range(1,6):
            shape=(7,0,pack(5,0),0) if method==5 else (
                7,0x4321,pack(method,12 if method in (1,2) else 0),0)
            bad=self.report(self.projected()+[
                event("model2_d3d9_original_unmirrored_geometry",*shape),
                event("model2_d3d9_original_present_result",7,0,1,0)])
            self.assertEqual(bad["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",bad["counts"])
        for invalid in ((0,0,pack(5,0),0),
                        (7,0x4321,pack(5,0),0),
                        (7,0,pack(5,1),0),
                        (7,0,pack(5,0),1),
                        (7,0x4321,pack(1,0),0),
                        (7,0x4321,pack(6,12),0),
                        (7,0x4321,pack(1,10000001),0)):
            with self.assertRaisesRegex(ValueError,"unmirrored geometry"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_unmirrored_geometry",*invalid),
                    event("model2_d3d9_original_present_result",7,0,1,0)])

    def test_raster_mode_up_source_and_late_unsafe_original(self):
        lineage=event("model2_d3d9_source_raster_mode_lineage",
                      21,7,pack(1,2),3)
        ok=self.report(self.projected()+[lineage,
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(ok["counts"]["original_raster_mode_lineage_witness"],1)
        self.assertEqual(ok["counts"]["same_witness_cpu_camera_present_candidate"],1)
        blocked=self.report(self.projected()+[lineage,
            event("model2_d3d9_original_raster_mode_unsupported",7,2,0,0),
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(blocked["counts"]["original_surface_failed"],1)
        wrong_frame=self.report(self.projected()+[
            event("model2_d3d9_source_raster_mode_lineage",21,8,pack(1,2),3),
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(wrong_frame["counts"]["source_identity_or_frame_mismatch"],1)
        for bad in ((7,pack(1000001,2),3),(7,pack(1,2),1000001)):
            with self.assertRaisesRegex(ValueError,"raster-mode"):
                self.report(self.projected()+[
                    event("model2_d3d9_source_raster_mode_lineage",21,*bad),
                    event("model2_d3d9_original_present_result",7,0,1,0)])
        for bad in ((7,0,0,0),(7,4,0,0),(7,2,0,1)):
            with self.assertRaisesRegex(ValueError,"raster mode"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_raster_mode_unsupported",*bad),
                    event("model2_d3d9_original_present_result",7,0,1,0)])
    def test_same_source_fixed_function_lineage_for_up_present(self):
        fixed=event("model2_d3d9_source_fixed_function_lineage",
                    21,7,pack(1,2),pack(3,4))
        complete=self.report(self.projected()+[fixed,
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(complete["counts"]["original_fixed_function_lineage_witness"],1)
        self.assertEqual(complete["counts"]["same_witness_cpu_camera_present_candidate"],1)
        for bad in ((0,pack(1,2),pack(3,4)),
                    (7,pack(1_000_001,2),pack(3,4)),
                    (7,pack(1,2),pack(3,1_000_001))):
            with self.assertRaisesRegex(ValueError,"fixed-function"):
                self.report(self.projected()+[
                    event("model2_d3d9_source_fixed_function_lineage",21,*bad),
                    event("model2_d3d9_original_present_result",7,0,1,0)])
        wrong=self.report(self.projected()+[
            event("model2_d3d9_source_fixed_function_lineage",
                  21,8,pack(1,2),pack(3,4)),
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(wrong["counts"]["source_identity_or_frame_mismatch"],1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",wrong["counts"])
        with self.assertRaisesRegex(ValueError,"fixed-function"):
            self.report(self.projected()+[fixed,fixed])

    def test_real_original_up_successful_draw_and_present_with_stable_cpu_join(self):
        events = self.projected() + [
            event("model2_d3d9_original_present_result", 7, 0, 1, 0),
        ]
        got = self.report(events)
        self.assertEqual(
            got["counts"]["original_source_draw_and_present_succeeded"], 1)
        self.assertEqual(
            got["counts"]["same_witness_cpu_camera_present_candidate"], 1)
        self.assertEqual(got["counts"]["physical_draw_phase_authenticated"], 1)
        self.assertEqual(got["counts"]["original_scene_phase_attested"], 1)
        self.assertEqual(got["examples"][0]["original_scene_ordinal"], 1)
        self.assertEqual(got["examples"][0]["original_draw_ordinal"], 12)
        self.assertEqual(got["physically_presented_same_witness_camera_callers"][0]
                         ["first_original_draw_ordinal"], 12)
        self.assertEqual(got["world_pass_proof"], "NOT_ESTABLISHED")
        self.assertFalse(got["adapter_auto_enable"])
        self.assertEqual(
            got["physically_presented_same_witness_camera_callers"][0]
               ["distinct_original_present_frames"], 1)
        self.assertFalse(
            got["physically_presented_same_witness_camera_callers"][0]
               ["world_pass_authorized"])

    def test_unsampled_original_draw_failure_poisoned_present_and_recovery(self):
        # One sampled UP succeeds, another original source Draw in the same
        # physical Present fails without a sampled witness.
        events = self.projected() + [
            event("model2_d3d9_original_draw_failed",
                  7, 2, 0x8876086C, 0x8888),
            event("model2_d3d9_original_present_result", 7, 0, 1, 0),
        ]
        got = self.report(events)
        self.assertEqual(got["counts"]["other_original_draw_failed"], 1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",
                         got["counts"])
        for bad in (0, 5):
            invalid = list(events)
            invalid[-2] = event("model2_d3d9_original_draw_failed",
                                7, bad, 0x8876086C, 0x8888)
            with self.assertRaisesRegex(ValueError, "invalid original Draw failure"):
                self.report(invalid)
        invalid = list(events)
        invalid[-2] = event("model2_d3d9_original_draw_failed",
                            7, 2, 0, 0x8888)
        with self.assertRaisesRegex(ValueError, "invalid original Draw failure"):
            self.report(invalid)
        # A later physical frame can recover with an independent source.
        recovered = self.report(
            events + self.projected(witness=22, frame=8) +
            [event("model2_d3d9_original_present_result", 8, 0, 1, 0)])
        self.assertEqual(
            recovered["counts"]["same_witness_cpu_camera_present_candidate"], 1)

    def test_physical_present_failure_and_unknown_source_never_candidate(self):
        events = self.projected() + [
            event("model2_d3d9_original_present_result",
                  7, 0x88760868, 1, 0),
        ]
        got = self.report(events)
        self.assertEqual(got["counts"]["physical_original_present_failed"], 1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",
                         got["counts"])
        # Missing original Present in a truncated private CSV fails closed.
        got = self.report(self.projected())
        self.assertEqual(got["counts"]["physical_original_present_missing"], 1)

    def test_original_draw_hresult_failure_even_with_real_present(self):
        events = self.projected()
        events[-1] = event("model2_d3d9_up_original_result",
                           21, 0x8876086C, 0x4321, pack(7, 3))
        events.append(event("model2_d3d9_original_present_result",
                            7, 0, 1, 0))
        got = self.report(events)
        self.assertEqual(got["counts"]["original_draw_failed"], 1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",
                         got["counts"])

    def test_source_mismatch_and_late_source_failure_are_rejected(self):
        events = self.projected()
        events[-1] = event("model2_d3d9_up_original_result",
                           21, 0, 0x9999, pack(7, 3))
        events.append(event("model2_d3d9_original_present_result",
                            7, 0, 1, 0))
        got = self.report(events)
        self.assertEqual(got["counts"]["source_identity_or_frame_mismatch"], 1)
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])

    def test_same_witness_fvf_stride_conflict_cannot_fake_world_candidate(self):
        events = self.projected()
        events[1] = event("model2_d3d9_up_source_fvf", 21,
                          0x144, 32, 7)  # source stride contradicts UP meta
        events.append(event("model2_d3d9_original_present_result",
                            7, 0, 1, 0))
        got = self.report(events)
        self.assertEqual(
            got["counts"]["source_identity_or_frame_mismatch"], 1)
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])

    def test_original_fixed_world_xyz_and_shader_up_are_distinct(self):
        events = [
            event("model2_d3d9_source_pass_context", 31,
                  7, 0xEFD, pack(640, 480)),
            event("model2_d3d9_up_source_fvf", 31, 0x142, 24, 7),
            event("model2_world_up_candidate", 31, 0x1111,
                  0x142, pack(4, 24)),
            event("model2_d3d9_source_scene_phase", 31, 7, 1, 1),
            event("model2_d3d9_source_draw_phase", 31,
                  7, 25, pack(0x1111, 4)),
            event("model2_d3d9_up_original_result", 31, 0,
                  0x1111, pack(7, 4)),
            event("model2_d3d9_original_present_result", 7, 0, 1, 0),
            event("model2_d3d9_source_pass_context", 32,
                  8, 0xEFD, pack(640, 480)),
            event("model2_d3d9_up_layout", 32, 0x2222,
                  pack(3, 32), pack(2, 2)),
            event("model2_d3d9_up_layout_frame", 32, 8, 0x2222, 0),
            event("model2_d3d9_cpu_shader_up_join_batch", 32,
                  pack(2, 2), pack(0, 0), 0x1234),
            event("model2_d3d9_cpu_shader_matrix_identity", 32,
                  0x1010, 0, 0x1234),
            event("model2_d3d9_cpu_shader_matrix_content", 32,
                  0x12345678, 0, 0x1010),
            event("model2_d3d9_cpu_shader_geometry_command", 32,
                  0x44, 0, 0x12345678),
            event("model2_d3d9_source_scene_phase", 32, 8, 2, 1),
            event("model2_d3d9_source_draw_phase", 32,
                  8, 26, pack(0x2222, 3)),
            event("model2_d3d9_up_original_result", 32, 0,
                  0x2222, pack(8, 3)),
            event("model2_d3d9_original_present_result", 8, 0, 1, 0),
        ]
        got = self.report(events)
        self.assertEqual(
            got["counts"]["original_source_draw_and_present_succeeded"], 2)
        self.assertEqual(got["counts"]["source_kind_fixed_xyz"], 1)
        self.assertEqual(got["counts"]["source_kind_shader_decl"], 1)
        self.assertEqual(
            got["counts"]["same_witness_cpu_camera_present_candidate"], 1)
        self.assertEqual(
            got["physically_presented_same_witness_camera_callers"][0]
               ["original_source_kind"], "shader_decl")

    def test_shader_profile_candidate_requires_physical_unique_source(self):
        import struct
        def fp(a, b):
            return int.from_bytes(struct.pack(">ff", a, b), "big")
        events = [
            event("model2_d3d9_source_pass_context", 32, 8, 0xEFD, pack(640, 480)),
            event("model2_d3d9_up_layout", 32, 0x2222, pack(3, 32), pack(2, 2)),
            event("model2_d3d9_up_layout_frame", 32, 8, 0x2222, 0),
            event("model2_d3d9_cpu_shader_up_join_batch", 32, pack(2, 2), 0, 0x1234),
            event("model2_d3d9_cpu_shader_up_source_cardinality", 32, 6, 0, 0),
            event("model2_d3d9_cpu_shader_up_fit_population", 32, 6, 6, 0),
            event("model2_d3d9_cpu_shader_matrix_identity", 32, 0x1010, 0, 0x1234),
            event("model2_d3d9_cpu_shader_matrix_content", 32, 0x12345678, 0, 0x1010),
            event("model2_d3d9_cpu_shader_geometry_command", 32, 0x44, 0, 0x12345678),
            event("model2_d3d9_private_vs_digest_lo", 32, 1, 2, 1),
            event("model2_d3d9_private_vs_digest_hi", 32, 3, 4, 0),
            event("model2_d3d9_cpu_projection_fit", 32, 0x1234, fp(320., 240.), fp(320., -240.)),
            event("model2_d3d9_cpu_projection_fit_quality", 32, 6, fp(0., 1.), 0),
            event("model2_d3d9_source_scene_phase", 32, 8, 2, 1),
            event("model2_d3d9_source_draw_phase", 32, 8, 26, pack(0x2222, 3)),
            event("model2_d3d9_up_original_result", 32, 0, 0x2222, pack(8, 3)),
            event("model2_d3d9_original_present_result", 8, 0, 1, 0),
        ]
        candidates = self.report(events)["shader_profile_candidates"]
        self.assertEqual(len(candidates), 1)
        self.assertEqual(candidates[0]["view_to_xr_diagonal_candidate"], [1, 1, -1])
        self.assertEqual(candidates[0]["vertex_shader_sha256"],
                         b"".join(i.to_bytes(8, "little") for i in range(1, 5)).hex())
        self.assertFalse(candidates[0]["world_pass_authorized"])
        self.assertFalse(self.report(events[:-1])["shader_profile_candidates"])
        events[9] = event("model2_d3d9_private_vs_digest_lo", 32, 1, 2, 2)
        self.assertTrue(self.report(events)["shader_profile_candidates"])
        events[9] = event("model2_d3d9_private_vs_digest_lo", 32, 1, 2, 3)
        self.assertEqual(self.report(events)["shader_profile_candidates"][0]["original_draw_family"], 3)
        indexed = list(events)
        indexed[1] = event("model2_d3d9_up_layout", 32, 0x2222, pack(4, 32), pack(2, 2))
        indexed[14] = event("model2_d3d9_source_draw_phase", 32, 8, 26, pack(0x2222, 4))
        indexed[15] = event("model2_d3d9_up_original_result", 32, 0, 0x2222, pack(8, 4))
        self.assertEqual(self.report(indexed)["shader_profile_candidates"][0]["original_draw_family"], 4)
        buffer = list(events)
        buffer[1] = event("model2_d3d9_shader_buffer_layout", 32, 0x2222, pack(2, 32), pack(2, 2))
        buffer[2] = event("model2_d3d9_shader_buffer_layout_frame", 32, 8, 0x2222, 0)
        buffer[14] = event("model2_d3d9_source_draw_phase", 32, 8, 26, pack(0x2222, 2))
        buffer[15] = event("model2_d3d9_vb_original_result", 32, 0, 0x2222, pack(8, 2))
        self.assertEqual(self.report(buffer)["shader_profile_candidates"][0]["original_draw_family"], 2)
        self.assertFalse(self.report(buffer[:-1])["shader_profile_candidates"])
        events[9] = event("model2_d3d9_private_vs_digest_lo", 32, 1, 2, 0)
        self.assertFalse(self.report(events)["shader_profile_candidates"])

    def test_no_main_depth_and_changing_geometry_do_not_establish_join(self):
        events = self.projected()
        events[0] = event("model2_d3d9_source_pass_context", 21,
                           7, 0xEFA, pack(640, 480))  # aux/unknown
        events.append(event("model2_d3d9_original_present_result",
                            7, 0, 1, 0))
        got = self.report(events)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",
                         got["counts"])
        self.assertTrue(main_depth_source(0xEFD))
        self.assertFalse(main_depth_source(0xEFA))

    def test_reject_duplicate_hresults_and_bad_physical_sample_count(self):
        events = self.projected()
        with self.assertRaisesRegex(ValueError, "duplicate original UP Draw result"):
            self.report(events + [events[-1]])
        with self.assertRaisesRegex(ValueError, "more UP results"):
            self.report(events + [
                event("model2_d3d9_up_source_fvf", 22, 0x144, 24, 7),
                event("model2_d3d9_up_meta", 22, 7, 0x4444, pack(3, 24)),
                event("model2_d3d9_source_draw_phase", 22,
                      7, 13, pack(0x4444, 3)),
                event("model2_d3d9_up_original_result", 22, 0,
                      0x4444, pack(7, 3)),
                event("model2_d3d9_original_present_result", 7, 0, 1, 0),
            ])
        with self.assertRaisesRegex(ValueError, "duplicate physical original Present"):
            self.report(events + [
                event("model2_d3d9_original_present_result", 7, 0, 1, 0),
                event("model2_d3d9_original_present_result", 7, 0, 1, 0),
            ])

    def test_late_failed_original_scene_revokes_previously_successful_draw(self):
        events = self.projected() + [
            # Original Draw succeeded, but the same genuine original scene
            # fails after that Draw and before physical original Present.
            event("model2_d3d9_original_scene_failed", 7,
                  2, 0x8876086C, 0x4321),
            event("model2_d3d9_original_present_result", 7, 0, 1, 0),
        ]
        got = self.report(events)
        self.assertEqual(
            got["counts"]["original_scene_transition_failed"], 1)
        self.assertNotIn(
            "original_source_draw_and_present_succeeded", got["counts"])
        self.assertFalse(
            got["physically_presented_same_witness_camera_callers"])
        with self.assertRaisesRegex(ValueError, "invalid original scene failure"):
            self.report(self.projected() + [
                event("model2_d3d9_original_scene_failed", 7,
                      2, 0, 0x4321)])
        # The following physical Present may re-establish an independent
        # actual scene. Old failed frame must not contaminate fresh source.
        next_frame = self.projected(witness=22,frame=8)
        got = self.report(events + next_frame + [
            event("model2_d3d9_original_present_result", 8, 0, 1, 0)])
        self.assertEqual(
            got["counts"]["original_scene_transition_failed"], 1)
        self.assertEqual(
            got["counts"]["original_source_draw_and_present_succeeded"], 1)
        self.assertEqual(
            got["counts"]["same_witness_cpu_camera_present_candidate"], 1)

    def test_failed_original_clear_is_physical_frame_poison_even_after_draw(self):
        events=self.projected() + [
            event("model2_d3d9_original_clear_failed",7,
                  3,0x8876086C,0x4321),
            event("model2_d3d9_original_present_result",7,0,1,0),
        ]
        got=self.report(events)
        self.assertEqual(got["counts"]["original_clear_failed"],1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",got["counts"])
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])
        bad=list(events)
        bad[-2]=event("model2_d3d9_original_clear_failed",7,3,0,0x4321)
        with self.assertRaisesRegex(ValueError,"invalid original Clear failure"):
            self.report(bad)
        bad[-2]=event("model2_d3d9_original_clear_failed",7,
                      3,0x8876086C,0)
        with self.assertRaisesRegex(ValueError,"invalid original Clear failure"):
            self.report(bad)
        recovered=self.report(events+self.projected(witness=22,frame=8)+[
            event("model2_d3d9_original_present_result",8,0,1,0)])
        self.assertEqual(recovered["counts"]["original_clear_failed"],1)
        self.assertEqual(recovered["counts"]["original_source_draw_and_present_succeeded"],1)

    def test_real_palette_lineage_and_late_up_eye_rejection(self):
        evidence=event("model2_d3d9_source_palette_lineage",21,7,pack(2,3),0)
        good=self.report(self.projected()+[
            evidence,event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(good["counts"]["original_palette_lineage_witness"],1)
        self.assertEqual(good["counts"]["same_witness_cpu_camera_present_candidate"],1)
        rejected=event("model2_d3d9_original_palette_mutation_rejected",7,0x4321,12,1)
        blocked=self.report(self.projected()+[
            evidence,rejected,event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(blocked["counts"]["original_surface_failed"],1)
        for bad in ((0,pack(2,3),0),(7,pack(1000001,3),0),(7,pack(2,3),1)):
            with self.assertRaisesRegex(ValueError,"palette"):
                self.report(self.projected()+[
                    event("model2_d3d9_source_palette_lineage",21,*bad)])
        with self.assertRaisesRegex(ValueError,"palette"):
            self.report(self.projected()+[evidence,evidence])
        mismatched=self.report(self.projected()+[
            event("model2_d3d9_source_palette_lineage",21,8,pack(2,3),0),
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(mismatched["counts"]["source_identity_or_frame_mismatch"],1)
        for bad in ((0,0x4321,12,1),(7,0,12,1),
                    (7,0x4321,10000001,1),(7,0x4321,12,3)):
            with self.assertRaisesRegex(ValueError,"palette"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_palette_mutation_rejected",*bad)])

    def test_real_texture_upload_lineage_and_late_up_eye_rejection(self):
        evidence=event("model2_d3d9_source_texture_upload_lineage",21,7,3,0)
        good=self.report(self.projected()+[
            evidence,event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(good["counts"]["original_texture_upload_lineage_witness"],1)
        locked=event("model2_d3d9_source_texture_upload_lineage",21,7,3,2)
        accepted=self.report(self.projected()+[locked,
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(accepted["counts"]["original_texture_upload_lineage_witness"],1)
        shape=event("model2_d3d9_source_texture_shape_lineage",21,7,pack(2,3),0)
        accepted_shape=self.report(self.projected()+[
            shape,event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(accepted_shape["counts"]["original_texture_shape_lineage_witness"],1)
        for bad_shape in ((0,pack(2,3),0),(7,pack(1_000_001,3),0),
                          (7,pack(2,3),1)):
            with self.assertRaisesRegex(ValueError,"cube/volume texture"):
                self.report(self.projected()+[
                    event("model2_d3d9_source_texture_shape_lineage",21,*bad_shape)])
        with self.assertRaisesRegex(ValueError,"cube/volume texture"):
            self.report(self.projected()+[shape,shape])
        self.assertEqual(good["counts"]["same_witness_cpu_camera_present_candidate"],1)
        rejected=event("model2_d3d9_original_texture_upload_rejected",7,0x4321,12,0)
        blocked=self.report(self.projected()+[
            evidence,rejected,event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(blocked["counts"]["original_surface_failed"],1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",blocked["counts"])
        for bad in ((0,0x4321,12,0),(7,0,12,0),
                    (7,0x4321,10000001,0),(7,0x4321,12,1)):
            with self.assertRaisesRegex(ValueError,"texture upload"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_texture_upload_rejected",*bad)])
        for bad in ((0,3,0),(7,1000001,0),(7,3,1000001)):
            with self.assertRaisesRegex(ValueError,"texture upload"):
                self.report(self.projected()+[
                    event("model2_d3d9_source_texture_upload_lineage",21,*bad)])
        with self.assertRaisesRegex(ValueError,"texture upload"):
            self.report(self.projected()+[evidence,evidence])
        mismatched=self.report(self.projected()+[
            event("model2_d3d9_source_texture_upload_lineage",21,8,3,0),
            event("model2_d3d9_original_present_result",7,0,1,0)])
        self.assertEqual(mismatched["counts"]["source_identity_or_frame_mismatch"],1)

    def test_real_original_surface_failure_blocks_same_witness_up(self):
        for method in range(1,71):
            events=self.projected()+[
                event("model2_d3d9_original_surface_failed",
                      7,method,0x8876086C,0x4321),
                event("model2_d3d9_original_present_result",7,0,1,0),
            ]
            got=self.report(events)
            self.assertEqual(got["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             got["counts"])
            recovered=self.report(events+self.projected(witness=22,frame=8)+[
                event("model2_d3d9_original_present_result",8,0,1,0)])
            self.assertEqual(
                recovered["counts"]["same_witness_cpu_camera_present_candidate"],1)
        for family in (1,2):
            rows=self.projected()+[
                event("model2_d3d9_original_buffer_mutation_rejected",
                      7,0x4321,5,family),
                event("model2_d3d9_original_present_result",7,0,1,0)]
            got=self.report(rows)
            self.assertEqual(got["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",
                             got["counts"])
        coverage=self.projected()+[
            event("model2_d3d9_original_buffer_hook_unobserved",7,0,0,0),
            event("model2_d3d9_original_present_result",7,0,1,0)]
        self.assertEqual(self.report(coverage)["counts"]["original_surface_failed"],1)
        for bad in ((7,0x4321,12,3),(7,0,5,1)):
            with self.assertRaisesRegex(ValueError,"invalid original buffer mutation"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_buffer_mutation_rejected",*bad)])
        for bad in ((7,1,0,0),(7,0,1,0),(7,0,0,1)):
            with self.assertRaisesRegex(ValueError,"invalid original buffer hook coverage"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_buffer_hook_unobserved",*bad)])
        drift=self.projected()+[
            event("model2_d3d9_original_lineage_drift",7,3,0x4321,5),
            event("model2_d3d9_original_present_result",7,0,1,0),
        ]
        result=self.report(drift)
        self.assertEqual(result["counts"]["original_surface_failed"],1)
        self.assertNotIn("same_witness_cpu_camera_present_candidate",result["counts"])
        for bad in ((5,0x4321,5),(3,0,5),(3,0x4321,0)):
            with self.assertRaisesRegex(ValueError,"invalid original surface failure"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_lineage_drift",7,*bad)])
        for active_mask in (1,2,3,0x80000000):
            frame=self.projected()+[
                event("model2_d3d9_original_instancing_active",7,active_mask,0,0),
                event("model2_d3d9_original_present_result",7,0,1,0)]
            result=self.report(frame)
            self.assertEqual(result["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",result["counts"])
        for bad in ((7,0,0,0),(0,1,0,0),(7,1,1,0),(7,1,0,1)):
            with self.assertRaisesRegex(ValueError,"invalid original active instancing source"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_instancing_active",*bad)])
        for frequency in (0,2,0x40000001,0x80000001):
            blocked=self.projected()+[
                event("model2_d3d9_original_instancing_unsupported",7,0,0x4321,frequency),
                event("model2_d3d9_original_present_result",7,0,1,0),
            ]
            result=self.report(blocked)
            self.assertEqual(result["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",result["counts"])
        for bad in ((7,0,0x4321,1),(7,0,0,2),
                    (0,0,0x4321,2),(7,0,0x4321,0x100000000)):
            with self.assertRaisesRegex(ValueError,"invalid original instancing source"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_instancing_unsupported",*bad)])
        for stage in (1,2):
            blocked=self.projected()+[
                event("model2_d3d9_original_stateblock_mutation",7,stage,0x4321,0),
                event("model2_d3d9_original_present_result",7,0,1,0),
            ]
            result=self.report(blocked)
            self.assertEqual(result["counts"]["original_surface_failed"],1)
            self.assertNotIn("same_witness_cpu_camera_present_candidate",result["counts"])
        for bad in ((7,0,0x4321,0),(7,3,0x4321,0),
                    (7,1,0,0),(7,1,0x4321,0x100000000)):
            with self.assertRaisesRegex(ValueError,"invalid original stateblock mutation"):
                self.report(self.projected()+[
                    event("model2_d3d9_original_stateblock_mutation",*bad)])
        for bad in ((0,0x8876086C,0x4321),
                    (71,0x8876086C,0x4321),
                    (2,0,0x4321),
                    (3,0x8876086C,0)):
            events=self.projected()+[
                event("model2_d3d9_original_surface_failed",7,*bad)]
            with self.assertRaisesRegex(ValueError,"invalid original surface failure"):
                self.report(events)

    def test_missing_or_inactive_original_scene_cannot_claim_camera(self):
        original = self.projected()
        got = self.report([e for e in original
                           if e[0] != "model2_d3d9_source_scene_phase"] +
                          [event("model2_d3d9_original_present_result",
                                 7, 0, 1, 0)])
        self.assertEqual(got["counts"]["original_scene_phase_missing"], 1)
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])
        inactive = list(original)
        inactive[-3] = event("model2_d3d9_source_scene_phase", 21, 7, 1, 0)
        got = self.report(inactive + [
            event("model2_d3d9_original_present_result", 7, 0, 1, 0)])
        self.assertEqual(got["counts"]["original_scene_phase_inactive"], 1)
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])
        wrong = list(original)
        wrong[-3] = event("model2_d3d9_source_scene_phase", 21, 8, 1, 1)
        got = self.report(wrong + [
            event("model2_d3d9_original_present_result", 7, 0, 1, 0)])
        self.assertEqual(got["counts"]["source_identity_or_frame_mismatch"], 1)
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])

    def test_missing_original_phase_cannot_claim_phase_attested_camera(self):
        events = [r for r in self.projected()
                  if r[0] != "model2_d3d9_source_draw_phase"]
        got = self.report(events + [
            event("model2_d3d9_original_present_result", 7, 0, 1, 0)])
        self.assertEqual(got["counts"]["physical_draw_phase_missing"], 1)
        self.assertEqual(got["counts"]["original_source_draw_and_present_succeeded"], 1)
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])

    def test_wrong_frame_family_or_caller_phase_cannot_qualify(self):
        for bad in [(8, 12, pack(0x4321, 3)),
                    (7, 12, pack(0x4321, 4)),
                    (7, 12, pack(0x9999, 3))]:
            with self.subTest(bad=bad):
                events = self.projected()
                events[-2] = event("model2_d3d9_source_draw_phase",
                                   21, *bad)
                got = self.report(events + [
                    event("model2_d3d9_original_present_result", 7, 0, 1, 0)])
                self.assertEqual(
                    got["counts"]["source_identity_or_frame_mismatch"], 1)
                self.assertFalse(
                    got["physically_presented_same_witness_camera_callers"])

    def test_cross_family_same_physical_phase_ordinal_rejected(self):
        events = self.projected()
        events.extend([
            event("model2_d3d9_up_meta", 22, 7, 0x4444, pack(3, 24)),
            event("model2_d3d9_source_draw_phase", 22,
                  7, 12, pack(0x4444, 3)),
        ])
        with self.assertRaisesRegex(ValueError, "duplicate original Draw phase"):
            self.report(events)

    def test_unrelated_vb_source_context_does_not_become_up_evidence(self):
        got = self.report([
            event("model2_d3d9_source_pass_context", 300, 7,
                  0xEFD, pack(640, 480)),
            event("model2_d3d9_original_present_result", 7, 0, 2, 0),
        ])
        self.assertFalse(got["counts"])
        self.assertFalse(got["physically_presented_same_witness_camera_callers"])

if __name__ == "__main__":
    unittest.main()
