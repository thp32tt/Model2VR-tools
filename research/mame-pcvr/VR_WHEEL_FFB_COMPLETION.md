# Model 2 PCVR completion and wheel/FFB gates (2026-12-04)

Keep ElSemi main and the GPL MAME research branch independent. No OutRun/webport changes.

## Existing ElSemi path
The separate Generic DD v2 backend is the only FFB/input owner. Keep its focus watchdog, command leases and legacy fallback. Desktop F11 numeric binding exists; complete XR-visible configuration, device selection/auto detection and live tests without opening a second torque owner.

## MAME 0.289 wheel and drive board
Upstream Daytona defines STEER (IPT_PADDLE, 0x20–0xe0, center 0x80), ACCEL (IPT_PEDAL) and BRAKE (IPT_PEDAL2), both 0x20–0xe0, plus neutral and gear 1–4, VR1–4. Use MAME native input binding to actual joystick axes/buttons first; verify MOZA R3 separate pedals, travel, polarity, neutral, disconnect/reconnect and foreground transitions. Do not transplant ElSemi memory offsets or open the wheel twice.

The optional apply_drive_trace.py instruments exact upstream model2.cpp blob 899828e6092c2aae0ed6d8d4d6f10f27bd10fb57. It logs the main CPU command in drive_board_w and the drive I/O board port D callback in driveio_port_w without changing their original behavior. Apply independently of apply_scene_tap.py. Set MODEL2VR_MAME_DRIVE_TRACE to a NEW local file before starting the patched MAME; unset for normal execution. Header M2DRIVE1 contains machine short name, rows contain sequence, emulated seconds, attoseconds, source (1 main command / 2 port D), unsigned raw byte. Bound to 8192 records; rejects backward timestamps and changed machine identity; no overwrite. This is diagnostic only, not complete motor output. Upstream port D is explicitly TODO main-CPU feedback; driveio2 has no bound output callbacks. Never interpret these bytes as signed torque or connect them to a physical actuator without verifying drive board I/O and game-specific semantics. No force is emitted by this patch.

Next: identify motor command/output semantics from actual drive board emulation and independent real game traces; implement authenticated fresh command transport and a sole-owner capability-based physical FFB backend with conservative initial gain, finite command lease, bounded slew and amplitude, zero force on stale command/focus loss/reset/disconnect/exit, manual disable, and separate explicit physical test. Synthetic vibration is not authentic FFB.

## Required completion gates
- P0: full encountered shaders, texture formats/mip/filter/sampler behavior, parity and unsupported-path handling.
- P1: real source projection/geometry attribution, pre-clipping and verified physical camera/scale.
- P2: multi-target effects, materials, shadow/depth/stencil and two-eye atomic composition.
- P3: actual vehicle/track/sky/HUD and calibrated spatial presentation; MAME live bounded producer/consumer transport, real OpenXR swapchain submission and fallback.
- P4: wheel/pedals/shifter/buttons, calibration, sole-owner FFB, F11 VR configuration, safe loss/reset/reconnect, packaging.
- P5: complete MAME build, actual legally owned game runtime, Quest 3/VDXR binocular 6DoF/IPD and measured frame time, physical MOZA R3 input and torque; preserve original mono fallback until proven.

CI and synthetic fixtures do not establish real gameplay or physical FFB. Original Daytona private evidence remains required. Do not publish ROMs or private traces. No new score until independent material exact-SHA verification succeeds.
