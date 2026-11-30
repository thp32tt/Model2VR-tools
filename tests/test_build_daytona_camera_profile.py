import copy
import unittest
from tools.build_daytona_camera_profile import STAGES, build_profile, derive_scale

class CameraProfileTest(unittest.TestCase):
    def setUp(self):
        self.sha = "a"*64
        self.candidate = dict(caller_rva=33, projector_rva=44, geometry_command=7,
            vertex_shader_sha256="b"*64, view_to_xr_diagonal_candidate=[1,1,-1],
            distinct_original_present_frames=4, world_pass_authorized=False)
        self.reports = {s: dict(world_pass_proof="NOT_ESTABLISHED", adapter_auto_enable=False,
            shader_profile_candidates=[]) for s in STAGES}
        for s in STAGES[:2]:
            self.reports[s]["shader_profile_candidates"] = [copy.deepcopy(self.candidate)]
        self.review = dict(exe_sha256=self.sha, independent_semantic_review=True,
            reference_lengths=[dict(reference_id="wheelbase",game_units=20,metres=2),
                dict(reference_id="width",game_units=15,metres=1.5)],
            near_game_units=.5,far_game_units=10000,
            rules=[dict(self.candidate,family=3,pass_=5,semantic_reviewed=True)])
        self.review["rules"][0]["pass"]=5

    def test_profile_has_measured_scale_and_source_rule(self):
        out=build_profile(self.sha,self.reports,self.review)
        self.assertIn("10 0.05 1000 1",out)
        self.assertIn("3 33 5 44 7 "+"b"*64,out)

    def test_control_reuse_and_missing_capture_reject(self):
        self.reports["hud"]["shader_profile_candidates"]=[self.candidate]
        with self.assertRaisesRegex(ValueError,"control"):
            build_profile(self.sha,self.reports,self.review)
        del self.reports["hud"]
        with self.assertRaisesRegex(ValueError,"seven"):
            build_profile(self.sha,self.reports,self.review)

    def test_reference_disagreement_rejects(self):
        self.review["reference_lengths"][1]["game_units"]=30
        with self.assertRaisesRegex(ValueError,"disagree"):
            build_profile(self.sha,self.reports,self.review)

    def test_duplicate_reference_rejects(self):
        sample=self.review["reference_lengths"][0]
        with self.assertRaisesRegex(ValueError,"duplicate"):
            derive_scale([sample,sample])

    def test_derive_clipping_from_both_original_races(self):
        del self.review["near_game_units"]
        del self.review["far_game_units"]
        for stage in STAGES[:2]:
            self.reports[stage]["shader_profile_candidates"][0]["clip_depth_fit_frames"] = [[.5, 10000], [.5, 10000]]
        self.assertIn("10 0.05 1000 1",build_profile(self.sha,self.reports,self.review))
        self.reports["race_b"]["shader_profile_candidates"][0]["clip_depth_fit_frames"][1][1]=20000
        with self.assertRaisesRegex(ValueError,"disagree"):
            build_profile(self.sha,self.reports,self.review)
