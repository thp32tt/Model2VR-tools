# MAME PCVR research (separate experimental branch)

This is independent GPL-2.0-or-later diagnostic code for the MAME 0.289 Model 2 driver, not a Port0r binary transplant. The pinned MAME 0.289 COPYING identifies the whole distribution as GNU GPL version 2; source file notices identify model2.cpp, model2.h, model2_m.cpp and model2_v.cpp as BSD-3-Clause. Preserve notices and provide corresponding source when distributing modified MAME. No ROM, APK, proprietary shader, cockpit asset or decompiled vendor source is included.

## Exact first integration
Obtain the official MAME tag mame0289 separately. Run python research/mame-pcvr/apply_scene_tap.py /path/to/mame first (check only), then with --apply. The patch checks the precise upstream Git blob and places the new header beside the driver. Build MAME with its documented toolchain; use a local dedicated output filename in MODEL2VR_MAME_SCENE_TRACE. At most four newly rendered frames per thread are recorded. Unset the variable for normal execution. Never publish captured game data by default.

The scene tap executes just before the original project/render calls, after the original window and z-bucket selection. It retains focus-scaled x/y, unmodified z/UV, texture header, luma, LOD, viewport, center and original draw ordering, plus CRTC and clip rect. It does not change original renderer inputs. This is a post-clipping snapshot, not a complete 3D world, and x/y are NOT metric coordinates. No claim of stereo output. The parser rejects incomplete frames and wrong traversal order. Synthetic C++ fixture tests the producer/parser.

## Remaining development
1. Attribute focus and view ownership at upstream geometry-command emission, before clipping/culling; do not infer a global focus for mixed views. Capture camera and calibrate physical scale.
2. Independently snapshot texture RAM, color translation, lighting, palette and tile layers; maintain atomic frame identity. Preserve board painter order and transparent/checker rules.
3. Build original GPU renderer with eye-specific transforms and separate HUD/secondary view composition. Integrate OpenXR/PCVR and existing wheel logic independently; test against real original MAME captures.
4. Maintain ElSemi main branch unchanged. Full MAME build and real ROM/Quest testing still required.

Sources: https://github.com/mamedev/mame/tree/mame0289 ; https://github.com/mamedev/mame/blob/mame0289/src/mame/sega/model2_v.cpp ; https://www.mamedev.org/legal.html .

## Per-polygon geometry attribution (M2SCENE2)

The exact 0.289 driver/header patch now associates each accepted polygon with its synchronous HLE object command's focus and object-to-view matrix. Direct-data commands are tagged separately; other raster sources are unknown. The active context is scoped and restored, not guessed from a later global focus. The original V1 trace remains readable without attribution. Matrix is NOT a camera-only transform. Save-state and live original ROM behavior remain unverified. Capture is post arcade clipping, so it cannot reconstruct omitted offscreen primitives.

## Independent two-eye geometry conversion

`stereo_packet.py TRACE PROFILE OUTPUT --frame N` produces a bounded little-endian M2EYE001 packet. Profile requires explicit window, viewport, center, focus, signed axis permutation, units_per_m, near/far and two local OpenXR-style positions/quaternions/asymmetric FOV tangents. No default Daytona camera or meter values are shipped. The selected exact view must contain only attributed object polygons with matching focus; unrelated views are omitted, counted and not called HUD. Position is de-focused without reapplying object matrix, transformed into each eye with inverse pose and projected into homogeneous D3D clip space. GPU clipping remains possible. The fan retains original polygon traversal and raw material metadata. `stereo_packet.hpp` is the native bounded reader, rejecting malformed, nonfinite, disordered and inconsistent fan records. This is a diagnostic geometry packet, NOT a full stereo frame or OpenXR submission. Synthetic tests are not a physical calibration.

## Native D3D11 two-eye preview

The independent x64 preview consumes the validated packet, allocates two genuine D3D11 color targets and separate stencil resources, and rasterizes the original triangle order using an independent first-writer stencil policy. Both eye targets are returned only after both submissions. It uses a dedicated context and diagnostic colors, not the real Model 2 material, texture or HUD implementation. No OpenXR swapchain submission or real-time MAME transport yet. Windows CI runs actual WARP pixel readback, checks both eyes differ in RGB, verifies a later overlapping primitive cannot overwrite the first, and checks an invalid right eye preserves the previous complete output. This is synthetic GPU execution, not a real game or headset test.

## Frame-coherent material capture (2026-12-03)
The pinned upstream hook now copies palette RAM, RGB translation tables, luma RAM, gamma table and both addressable 1 MiB texture sheets before the original raster pass. Canonical LE words are stored in ordered 256-byte hex records in the same diagnostic frame; final END declares exact material size. Incomplete/missing blocks reject the whole frame. M2EYE002 carries material bytes alongside the same geometry; old geometry-only M2EYE001 remains supported. This is a bounded offline capture, not real-time transport. Original MAME `model2rd.ipp` (BSD-3-Clause, blob a02143be1f9a12385c81ac425b151a556b754e80) establishes the color and texture layout. No original ROM data is stored in Git.

## D3D11 material pass
The same native eye targets now consume M2EYE002's original palette, luma, RGB translation/gamma and two texture sheets as one immutable typed GPU buffer. The vertex/pixel shader handles perspective interpolated raw UV, original 4-bit tiled addressing, base-level bilinear sampling, mirror/wrap, solid and textured color lookup, checker and transparent discard before stencil ownership. Geometry-only V1 packets retain diagnostic colors. Texture extent outside the addressable sheet rejects the pair. Base mip only: original depth-driven mip selection, trilinear and microtexture are not yet implemented; checker parity is per-eye output pixel rather than arcade raster pixel. WARP tests compare exact synthetic RGB and verify checker/transparent holes. This is not a complete Model 2 renderer or a real ROM/VR test.

## Original-depth texture filtering
M2EYE003 extends material packets with original preprojection board z per corner. Older 001/002 remain readable (002 uses base mip). Perspective interpolation of original z drives the pinned MAME fixed log2 table, original LOD bias, alternating mip sheet/address, trilinear mix and microtexture branch. HLSL carries original depth independently of XR clip depth. WARP fixtures exercise exact base/mip selection and blending with known distinct sheet contents. This is an independently adapted GPU implementation of upstream BSD raster rules, not a verified full-scene match; original arcade and VR pixel footprints differ. No live ROM/HMD validation.

## Original 2D layer capture
MAME screen_update now owns the diagnostic scene transaction. Its original background bitmap (palette clear plus lower tile layers) is captured before 3D rasterization, and the upper tile layer bitmap is captured before its final transparent copy. Both are bounded RGBA8 planes in the original clip rectangle; foreground zero pixels are transparent. A frame publishes only when both planes, geometry and material are complete. M2EYE004 transports both planes with origin/dimensions. This captures tile layer ownership, NOT verified HUD semantic identity or a physically placed VR HUD. Repeated cached frames and raster test mode are skipped.

The opt-in `Render(..., true)` now composites original background / independent 3D eye / foreground in original raster order, with transparent foreground pixels leaving 3D intact. Default geometry-only output is unchanged. Both planes are flat diagnostic overlays stretched to the target, NOT a spatially placed HUD, not a stereo sky, and not intended as a final OpenXR presentation policy. WARP tests verify exact pixels from all three passes and reject a damaged plane before replacing the previously published pair.

## 2026-12-03 handoff

Latest material implementation `e22523e2b343c6baab5ed857fd4421865b98b153`. Exact Public tools run 47020613872 and MAME scene tap run 47020613891 (Linux producer, pinned source patch anchors, native Windows WARP) SUCCESS. Five new verified source changes: material snapshot, native material shader, source-depth MIP/microtexture, actual tile layer capture, optional GPU composition. No real-game capture or whole MAME compilation. Next: native producer/consumer transport with frame identity and ownership; first real Daytona capture; identify camera/view/physical scale and pre-clipping geometry; make independently placed HUD/secondary-view layers; OpenXR compositor and wheel path. Preserve ElSemi main and original MAME fallback. Do not treat this bounded four-frame diagnostic as production VR or claim 120 Hz.

## License notices

New independent research files retain their GPL-2.0-or-later SPDX identifiers. When integrated into the pinned MAME distribution, comply with its GPL version 2 COPYING and corresponding source obligations; do not infer a later-version license for the entire upstream program from our own file headers. Upstream Model 2 source headers are BSD-3-Clause; the GPU material implementation adapts those public rules and its original log lookup table. The full BSD notice and GPL v2 text are included in `LICENSES/`. No Port0r proprietary code, shader source, ROM or cockpit asset was copied. See upstream COPYING at https://github.com/mamedev/mame/blob/mame0289/COPYING and model2rd.ipp at https://github.com/mamedev/mame/blob/mame0289/src/mame/sega/model2rd.ipp .
