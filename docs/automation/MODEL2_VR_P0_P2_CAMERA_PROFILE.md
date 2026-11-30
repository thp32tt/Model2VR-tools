# P0–P2: local calibrated GPU camera route (2026-11-30)

This is an opt-in fixed-function D3D9 route, NOT a completed Daytona runtime. Without MODEL2VR_CAMERA_PROFILE the original experimental shader shift stays unchanged. A requested invalid profile or unknown/unsupported Draw must fall back to original mono.

Private whitespace-separated format:
- MODEL2VR_CAMERA_V1
- lowercase running original EXE SHA-256 (64 hex digits)
- nine row-major game-view-to-XR axis coefficients
- game units per metre, near metres, far metres, rule count (1–128)
- each rule: Draw family (1 DP, 2 DIP, 3 DPUP, 4 DIPUP), decimal caller RVA, pass (1 world, 2 sky, 3 HUD, 4 auxiliary)

No duplicate rules or trailing tokens. World rule required. Set MODEL2VR_CAMERA_PROFILE to the private file path before launching. Native stereo and query hook opt-in still apply. Do not fabricate a profile; independent original seven-session capture and calibration are required. No private addresses or ROM are distributed.

P0: validates explicit local calibration/pass profile and binds it to the on-disk EXE digest. This is version binding, not gameplay authentication.
P1: actual fixed-function XYZ Draws use the original view composed with recentered tracked eye rotation/position, metric conversion, and asymmetric FOV projection. Both original matrices are restored after replay.
P2: sky orientation only, HUD depth-disabled unchanged, classified auxiliary unchanged. All four Draw families forward caller RVA. Unknown/unsupported Draw invalidates speculative eye pair. Existing original Draw/Present and mono fallback retained.

Remaining blockers: known Daytona shader-UP world candidate is not fixed-function XYZ; recover actual CPU/shader camera and geometry before claiming Daytona 6DoF. Profile caller rules alone cannot prove gameplay. Full material, HUD, sky, auxiliary surface parity and physical Quest/FFB remain untested. No automatic World3D promotion. No release as completed native VR.
