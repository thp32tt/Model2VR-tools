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

## V2 shader-UP route

The actual observed Daytona shader declaration is supported conditionally via a second path. V2 format uses MODEL2VR_CAMERA_V2. Existing rules 1–4 are unchanged. Additional pass 5 (clip world) and 6 (clip sky) require family 3 and three extra fields: decimal independently verified CPU projector caller RVA, nonzero geometry command, lowercase SHA-256 of the actual vertex shader. Strict VS2/VS3 position-pass-through semantics must also pass at runtime; no digest alone grants eligibility. All original source vertices must match a single same-thread CPU projection batch (2–64 triangles), exact geometry command, original depth convention and coherent W/depth scale. Both independent clip-space batches preserve original colors, UV, shader and D3D material. The original GPU performs near/frustum clipping and depth/blend. Unknown shader or unmatched geometry rejects the entire stereo pair; no experimental X shift in profile mode.

Set MODEL2VR_CAPTURE_SHADER_DIGEST=1 for local private diagnostics to record digest words and pass-through result on sampled original shader UP. The original bytecode is never logged. Interpret digest words as little-endian uint64 chunks in low/high order. This still needs original race/control captures and operator calibration; no profile is bundled. Explicit shader/world and fixed-function world families cannot mix in one frame without future cross-family proof. Strict mode requires original color/depth initialization, all mirrored draw and surface operations, and rejects an incomplete eye pair. The original shader candidate may not pass these checks; do not assume that the observed original shader is passthrough or that any capture matches. No actual runtime validation performed.

## Private candidate extraction

`python tools/model2_up_draw_outcomes.py <local-original.csv> --output <private-report.json>` now extracts same-witness shader digest, CPU projector, geometry command and candidate basis signs only after unique projector population and successful physical Draw/Present. Compare independent race and nonrace captures locally. No world authorization or metric scale is inferred. The synthetic native test also exercises original clip-UP reprojection and unchanged color/UV bytes, including atomic rejection on wrong geometry command.

## Extended shader and UP topology implementation

Straight-line original VS2/VS3 arithmetic on position-independent color/UV/constants is now admitted by component provenance; exact position through temporaries/swizzles is supported. Any position-dependent varying or nonidentity clip position is rejected. GPU executes the original shader; this is not a universal shader interpreter. Clip rules now accept family 4 indexed UP; source index windows are copied and checked, list/strip/fan are expanded for CPU witness joining, then original topology/indexing is retained during GPU replay. Shared source vertices are matched with original vertex identities. The 64-triangle and 2048-declared-vertex bounds remain. No original shader or calibration is bundled.

## Independent calibrated MRT and effect-target route

The opt-in calibrated path now tracks six independent source color targets and six source depth identities, with up to four simultaneous color outputs and per-eye texture-backed targets. Draw, Clear, StretchRect, UpdateSurface and ColorFill use physical target identities; known render-to-texture dependencies bind matching eye textures (including pixel and VS3 vertex samplers), unknown or incomplete targets reject. Original RT slots, depth, viewport, scissor and texture bindings are restored on every attempt. Depth/stencil initialization and first full color writes are independent. The legacy experimental route is unchanged. The CPU direct-world target gate remains strict; the calibrated GPU route can retain a complete exact-count replay for auxiliary/MRT/raster-policy flags only, not foreign writes or lifetime errors. Synthetic replay SetRT/DS/viewport/scissor bypass physical source accounting. Bounds, cube/volume/multi-mip RTs, unknown textures, nonidentity shader position, missing captures and runtime parity remain limitations. No physical game/HMD test.

## Source-calibrated metric profile tool

`python tools/build_daytona_camera_profile.py --exe <local exe> --captures <seven stage CSV folder> --review <private measured reference JSON> --output <new private profile>` re-audits the original captures, rejects duplicate/changed session data, cross-checks the repeated shader identity against controls, and computes units-per-metre from two or more independent physical reference lengths with agreement within 3%. Review JSON contains exe_sha256, independent_semantic_review=true, near_game_units, far_game_units, reference_lengths [{reference_id, game_units, metres}], and reviewed rules (family, caller_rva, pass, semantic_reviewed=true; clip rules additionally include projector_rva, geometry_command, vertex_shader_sha256, view_to_xr_diagonal_candidate). It never invents measurements or promotes an unreviewed candidate. Only creates a new local profile. The private repository has no runtime race/control CSV captures or actual metric references at this revision. Shader output that is not exact clip pass-through remains unimplemented at this point.

Original surface writes now have a one-use same-thread mirror ticket in strict mode; an unsupported, absent, nested or failed mirror rejects the whole frame. CPU direct-world invalidation is retained. The legacy mode still revokes on post-eye source writes.

## Original shader epilogue route

For an explicitly digest-matched clip profile whose shader is not a strict position passthrough, the renderer now parses VS2/VS3 straight-line arithmetic, tracks actual float constants and affine position dataflow, evaluates original clip coordinates from the captured vertices, and verifies their correspondence against the original CPU projector. It caches a driver-validated vertex shader variant that retains original shader operations and non-position outputs, redirecting the original position result through a spare temporary and appending four DP4 eye-projection operations using otherwise unused constants. All original shader and constant state is restored after both eyes. Non-affine position, flow control, relative addressing, unknown opcodes and mismatched source projection/depth reject. This is source implementation, not proof of the actual Daytona shader; the private capture/metric profile remains missing. Reference: Microsoft D3D9 shader instruction and parameter token documentation.

## Original vertex/index-buffer shader source

All four Draw families can now use clip profiles. DrawPrimitive/DrawIndexedPrimitive use an exact 32-byte original shader declaration, actual stream-zero buffer offset, original signed BaseVertexIndex and 16/32-bit index window, guarded read-only Locks and confirmed Unlock. Original VB/IB are never modified or replaced; the verified shader epilogue changes the final clip position only. Write-only buffers, other vertex declarations, missing correspondence, and unsupported topology still reject. Private automatic profile generation still requires independently reviewed matching source evidence.

## Affine diagnostic and offscreen bootstrap

Private shader digest capture distinguishes strict pass-through (1), supported affine output evaluated with actual original constants (2), and unsupported (0). Both recognized modes still require physical draw outcomes, unique CPU correspondence, and independent review. Calibrated target initialization no longer depends on the initial pass being full-size or depth-bound; actual source targets and depth are allocated and validated independently at their Clear/Draw boundaries. This does not infer actual camera scale or scene ownership.

## Final color provenance

A successful calibrated world draw marks only its slot-zero color. A complete verified surface copy propagates this identity to its destination. Full clears, fills and static uploads erase it; a frame cannot be published as stereo merely because an unrelated auxiliary world draw occurred. Texture-composited world whose final shader sampling is not independently proven remains fail-closed. This is intentionally conservative rather than a claim of complete effect coverage.

## Numerical shader source evaluation

The calibrated renderer retains the affine fast path and now also evaluates supported non-affine straight-line VS2/VS3 output on the original exact FLOAT4/D3DCOLOR/D3DCOLOR/FLOAT2 vertices and current constants. The real shader still executes on GPU with the position-only epilogue; numeric output must satisfy the original CPU correspondence and calibrated depth checks. Unknown, undefined or nonfinite position output fails closed. Control flow/relative addressing remain unsupported. Reference: Microsoft Learn VS3 instruction set (dx9-graphics-reference-asm-vs-instructions-vs-3-0).

## Private shader evidence across original UP topologies

The actual read-only sampled source path now handles list, strip and fan plus 16/32-bit IndexedUP with the real original index identities. Numeric shader evaluation is represented by diagnostic mode 3; private candidates still require complete same-witness CPU source, genuine Draw and Present outcomes, and independent review. Family 3 and 4 are separate identities, never merged in the profile builder. No new proprietary data is stored by this implementation.

## Measured clipping depth from original shader and CPU source

Same-witness source depth and homogeneous shader output now fit forward perspective near/far in game units (with span, residual, W consistency and extrapolation gates). The private report retains up to 128 independent frame fits per candidate, rejects conflicts, and profile generation may derive near/far from both original race captures when manual values are omitted. Metric scale still needs real physical reference lengths; no actual Daytona numerical value is claimed.

## Final shader texture composition (V3)

Explicit local MODEL2VR_CAMERA_V3 supports reviewed pass 7 (Composite). All four original Draw families admit a verified two-triangle fullscreen XYZRHW/TEX1 quad only with an initialized per-eye world texture, no other MRT, exact unblended raster state, and either fixed-function identity stage or actual PS2/PS3 one-sampler TEXLD/MOV identity. Full source UV coverage and rectangle diagonal are checked. Original Draw, shader and bindings are retained; after both eyes and restoration succeed, the destination color is marked initialized and world-bearing. Unknown effects and arbitrary post-processing shader output still cannot confer world ownership. Legacy profiles are unchanged.

## Bounded original shader conditional execution

VS2/VS3 structured IF boolean and IFC scalar comparison, ELSE/ENDIF and DEFB are now parsed, with bounded nesting and validated forward branch destinations. The numeric source evaluator follows actual per-vertex condition values and original device boolean constants, while the GPU variant preserves the original control flow. Unsupported loops, calls, predicates, relative addressing and other unknown operations still reject rather than guess. No actual Daytona shader inventory or measured runtime parity is claimed.

## Larger original projection batches

The actual calibrated correspondence path now admits up to 128 original triangles / 384 corners and preserves 512 source projector calls per original Draw. A generation-stamped spatial hash narrows the existing pixel-tolerance search to adjacent cells, keeps every original CPU identity and refuses overflow instead of overwriting old evidence. Native UP index-copy bounds, VB expansion and optical fit use the same capacity; passive diagnostic sampling remains eight triangles. No FPS improvement is claimed without a real game measurement.

## Original shader loops and subroutine control flow

Structured LOOP/ENDLOOP, REP/ENDREP, BREAK/BREAKC, DEFI and device integer constants are supported in the numerical position evaluator. CALL/CALLNZ, LABEL, RET are validated as forward-only subroutines; the GPU position epilogue is inserted before main RET, not after subroutines. A bounded instruction budget, call/loop stack and actual evaluated position prevent unsupported control flow from granting stereo world ownership. Relative addressing and unsupported instructions still fail closed. Reference: Microsoft D3D9 instruction opcode reference and vs_3_0 instructions.

## Original shader relative float-constant reads

MOVA with exact integral inputs and constant-relative a0/aL source operands are preserved in the original shader variant. The CPU evaluator follows original loop start/increment and restores nested loop address state; it reads the full original float constant bank for these programs. Every evaluated relative address must stay in bounds and avoid the four reserved eye constants, including indirect matrix rows and non-position outputs. Fractional MOVA, unsupported relative input/output operands and invalid addresses fail closed. CPU/GPU rounding and actual game shader inventory still require physical verification. Reference: Microsoft D3D9 shader relative addressing and mova instructions.

## V4 shared-callsite physical render pass selection

Optional local MODEL2VR_CAMERA_V4 uses exact main/offscreen target identity, D3D9 depth mode (+1), alpha blend enable, vertex/pixel shader SHA256 (or '-' for absent shader), and coherent original CPU geometry command for clip passes. Distinct reviewed passes can share one physical Draw callsite. Overlapping rules are rejected both by profile builder and loader; a missing/mixed context never defaults to a world pass. Shader identity caching retains COM ownership and is reset with device resources. V1–V3 profile behavior is unchanged. Actual source classification still requires original game evidence and review.

## Small original world and sky draw continuation

A single triangle or shared four-vertex quad no longer necessarily rejects the calibrated scene: the original Draw must freshly join every source corner with injective CPU evidence and match the previously admitted same-Present, same-projector, same-viewport optical fit to half a pixel, as well as calibrated W/depth and axis sign. World and sky use independent per-frame optical references. Small batches cannot establish their own first optical fit; no previous source vertices are reused. Existing CPU direct-world authentication still requires six independent observations by default.

## Actual shader vertex/index-buffer evidence

With MODEL2VR_CAPTURE_SHADER_DIGEST=1, the original buffer Draw families now use the exact same bounded read-only VB/IB window and CPU shader evaluation as calibrated replay. Their shader-layout witness and physical VB HRESULT are independently distinguished from UP in the private source audit; all four original Draw families can generate reviewed clip profile candidates. The original D3D9 UP/Buffer outcomes and Present still must authenticate the same witness. Ordinary fixed-function buffer reports are not promoted. Native CI now triggers on every calibrated shader/geometry header change.

## V5 measured optics before the first small Draw

Physical, same-witness projected camera fits are archived as normalized center/focal coordinates with independent sample counts per original Present. The local builder can produce V5 (`use_measured_optics=true`, exact V4 context fields required) only after two independent matching fits per required capture stage, rejecting conflicts. V5 bootstraps small world/sky Draws even before a large current-frame batch, but every current original vertex must still freshly join and match the measured optics within half a pixel, with original W/depth/axes checks. Historical evidence is not counted as a new physical source capture. No actual Daytona metric or optical values are shipped.

## V6 shadow and world-effect pass routing

Explicit reviewed V6 pass kinds 8/9 (fixed/clip shadow) and 10/11 (fixed/clip world effect) use the same calibrated world camera while preserving the exact original blend/stencil/depth/raster and pixel-shader state. Shadows require original Z depth; effects can use the original depth-disabled route. Neither shadow nor effect marks world color or increments world-scene proof. V6 requires exact contextual selectors and optional measured optics for clip passes, and still requires a real reviewed world pass. Contextual fixed-function vertex draws may retain an exact original pixel shader; legacy behavior is unchanged. Mixed world camera families remain conservatively gated pending physical source parity.

## Runtime shader creation inventory and ABI correction

Original private EXE inspection found isolated shader model version markers and no validated complete embedded shader programs. Runtime creation must be observed. `MODEL2VR_CAPTURE_SHADER_DIGEST=1` enables optional CreateVertexShader / CreatePixelShader metadata hooks (original EXE caller, primary device, no internal replay). The hooks record only digest, version, bounded instruction histogram and parser category; no raw code. SM1 or malformed streams are explicitly unclassified. ProcessVertices now uses SDK slot 85, not CreateVertexShader slot 91; compile-time SDK layout checks cover all three methods. Capture is diagnostic only, not proof of usage, calibration or native stereo. Use `python tools/model2_shader_inventory.py <private.csv>` locally.

## VS3 predicate-controlled branches

The numerical original-position evaluator now models per-component SETP comparisons and scalar predicate IF, CALLNZ and BREAKP, including logical NOT and uninitialized-lane rejection. Original bytecode and non-position operations remain on the GPU. Instruction-level predication and vertex texture reads are still unsupported; this is a bounded evaluator expansion, not complete shader coverage or original Daytona runtime proof. Reference: Microsoft D3D9 VS3 predicate register and shader instruction documentation.

## VS3 instruction predication, sincos, and bounded original vertex texture evaluation

The original vertex-position evaluator now supports component-swizzled p0 arithmetic predication (NOT included), preserving destination lanes that do not execute; invalid predicate lanes reject, and fully disabled instructions do not read indirect constants. VS3 sincos uses the original replicated angle in [-pi,pi] and preserves the other destination components. TEXLDL accepts declared 2D vertex samplers and samples per-Draw immutable snapshots of actual single-level managed A32B32G32R32F point/clamp textures at LOD 0; missing/unsupported texture contents remain unknown, never invented. The native GPU executes the unchanged texture instructions and sampler state. Unbound texture produces specified 0001. Exact interior texel boundaries are rejected conservatively. Other texture formats, mip/filter modes and dynamic/RT source-position sampling are unimplemented. Indexed clip replay also caches original shader output by source vertex identity for the current Draw, while all original CPU corner witnesses remain mandatory. No physical runtime parity or metric calibration is claimed.

## Expanded source joins and bounded target/effect lifetime

The same physical CPU/GPU Draw join now admits 256 triangles / 768 expanded corners with 1024 source projector calls. A bounded full-key reverse hash replaces the quadratic vertex-ID scan while preserving injective corner ownership and exact same-thread source provenance. Source identities that collide in the hash are still distinct. Passive diagnostics remain at eight triangles. Independent eye color/depth pools now reclaim only identities not touched in the current original frame, after per-frame readiness/world flags have been revoked; currently captured/mapped resources cannot be evicted. Reviewed contextual fullscreen composites additionally support an exact single world texture TEXLD followed by MUL or MAD with original current positive, bounded RGB gains/bias and unchanged alpha. The original shader executes on each eye with the matching world texture and original raster state; arbitrary shaders, additional samplers, clipping/blending, zero gains, inline definitions and unsupported constants remain rejected. No physical game parity, calibration or measured performance is claimed.

## Independent depth coverage and private texture diagnostics

A compatible original D3D9 depth surface may be larger than its color target, provided dimensions cover it and multisample type/quality match. Each eye pair records only initialized top-left extents from successful full original clears; depth and stencil are tracked separately. Two incomparable initialized rectangles cannot confer the missing corner of their bounding box. Enabled restrictive scissor prevents a full-clear claim, and new frames revoke all coverage. Private shader position diagnostics now read the same bounded original vertex texture snapshots as replay, so supported TEXLDL can participate in genuine evidence without inventing texture contents. Actual scene capture and HMD performance are still required.
