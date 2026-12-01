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

    def test_contextual_profile_separates_shared_caller(self):
        world = self.review["rules"][0]
        world.update(target_kind=1, z_mode=2, blend_mode=0,
                     source_vs="b"*64, source_ps="-")
        self.review["rules"].append(dict(family=3, caller_rva=33, pass_=3,
            semantic_reviewed=True, target_kind=1, z_mode=1, blend_mode=1,
            source_vs="-", source_ps="-"))
        self.review["rules"][1]["pass"] = 3
        result = build_profile(self.sha, self.reports, self.review)
        self.assertTrue(result.startswith("MODEL2VR_CAMERA_V4"))
        self.assertIn("3 33 3 1 1 1 - -", result)
        self.review["rules"][1].update(z_mode=2, blend_mode=0, source_vs="b"*64)
        self.review["rules"][1]["pass"] = 4
        with self.assertRaisesRegex(ValueError, "overlapping"):
            build_profile(self.sha, self.reports, self.review)

    def test_buffer_shader_profile_uses_original_buffer_family(self):
        for stage in STAGES[:2]:
            self.reports[stage]["shader_profile_candidates"][0]["original_draw_family"] = 2
        self.review["rules"][0]["family"] = 2
        self.assertIn("2 33 5 44 7 "+"b"*64, build_profile(self.sha,self.reports,self.review))

    def test_measured_optics_bootstrap_from_both_races(self):
        self.review["use_measured_optics"] = True
        self.review["rules"][0].update(target_kind=1, z_mode=2, blend_mode=0,
                                        source_vs="b"*64, source_ps="-")
        for stage in STAGES[:2]:
            self.reports[stage]["shader_profile_candidates"][0]["optical_fit_frames"] = [[.5,.5,.5,-.5,6],[.5,.5,.5,-.5,7]]
        result = build_profile(self.sha,self.reports,self.review)
        self.assertTrue(result.startswith("MODEL2VR_CAMERA_V5"))
        self.assertIn(" 6 0.5 0.5 0.5 -0.5",result)
        self.reports["race_b"]["shader_profile_candidates"][0]["optical_fit_frames"][1][2] = .6
        with self.assertRaisesRegex(ValueError, "optical fits disagree"):
            build_profile(self.sha,self.reports,self.review)

    def test_shadow_effect_passes_do_not_create_world_ownership(self):
        self.review["rules"][0].update(target_kind=1, z_mode=2, blend_mode=0,
                                        source_vs="b"*64, source_ps="-")
        self.review["rules"].append(dict(family=3, caller_rva=34, pass_=8,
            semantic_reviewed=True,target_kind=1,z_mode=2,blend_mode=1,
            source_vs="-",source_ps="-"))
        self.review["rules"][1]["pass"] = 8
        result = build_profile(self.sha,self.reports,self.review)
        self.assertTrue(result.startswith("MODEL2VR_CAMERA_V6"))
        self.assertIn("3 34 8 1 2 1 - -",result)
        self.review["rules"][1]["z_mode"] = 1
        with self.assertRaisesRegex(ValueError,"shadow selector"):
            build_profile(self.sha,self.reports,self.review)
