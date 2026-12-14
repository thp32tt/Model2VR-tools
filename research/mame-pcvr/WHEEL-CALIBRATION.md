# Daytona selected wheel: measured profile only

No automatic axis assignment or force feedback. Use the exact MAME DirectInput device ID
reported by the verbose Desktop/Capture session. Separate USB devices must not be
combined into one profile; native MAME bindings remain available if needed.

1. Start Capture mode with a new directory and the exact -WheelProbeId.
2. With the wheel at its intended physical rotation setting, hold left limit, center
   with both pedals released, right limit, gas fully pressed, and brake fully pressed
   one at a time. Hold each position long enough to be sampled (at least 50 ms;
   a second is preferable). Press and release each gear/paddle to be mapped.
3. Exit the game before reading the trace. Use DaytonaWheelCalibrate.exe --inspect
   wheel.tsv to see sequence numbers, normalized axes and held button indices.
4. Supply actual axis indices (0..7), the five observed sequence numbers in the order
   left, center/released, right, gas pressed, brake pressed, and seven explicit button
   indices: neutral, 1, 2, 3, 4, paddle-down, paddle-up. Use -1 for an unused button.
   No sample numbers or device assignments are assumed. All five samples and
   press/release evidence must be from the same connected segment. An existing profile
   is never overwritten. The tool uses the same C++ parser as the actual game input.
5. Launch with -WheelProfile followed by the generated profile path. The launcher
   checks its syntax and the game still checks the exact device identity and freshness.
   Confirm physical left/right, pedals, neutral and gears before driving. Use the
   default native MAME input when the profile cannot represent the hardware setup.

For the calibrator command-line syntax run the executable with no arguments.
Use simple ASCII local paths (the current MAME environment/file path bridge uses
narrow strings). Do not share traces containing device identifiers publicly.
No physical HMD, wheel response, or drive-board motor semantics are certified.

### Selected wheel admission (ITER132)

Actual committed Daytona cabinet ADC and gearbox reads emit a bounded transition-only `DaytonaVR wheel admission` diagnostic. `REARM_REQUIRED` includes a bitmask of currently unmet configured conditions: paddles released (1), steering centered (2), accelerator released (4), brake released (8), shifter neutral (16). Combined bits mean joint admission is still blocked. `LIVE` means software cabinet input admitted, not physical FFB acceptance. Pause, provider close, reset, loss, expiry, malformed poll, capability change, mapping rejection and journal overflow are distinguished. No debugger read or force output is introduced.

The packaged launcher writes `wheel-admission.txt` for an intact selected profile from the actual committed ADC/gearbox log. It checks bounded row sequence, nondecreasing generation, exact reason/mask, duplicate observations and the explicit 256-row cap. Incomplete logs are labeled LOG_INCOMPLETE; missing observations are UNOBSERVED. This does not reconstruct all intervening provider transitions or a terminal hardware state. A paused/reset machine cannot report a ready provider when the provider remains closed.

### Operator response curve (ITER133)

Both selected DirectInput and native ADC profiles optionally accept `response_curve steering gas brake` (each finite exponent 0.5..2, default 1). The packaged calibrator accepts `--response-curve steering gas brake` for selected capture generation and both native creation modes. Exponent 1 preserves existing arithmetic; values above 1 soften intermediate travel and below 1 increase it, after the measured deadzone and saturation, without changing the 32/128/224 steering or 32/224 pedal endpoints. Existing profiles remain linear. This is an explicit operator preference, not a measured MOZA setting, wheel rotation or motor force. The actual selected wheel rearm requires both linear and shaped ADC neutral/released values; a curve cannot weaken the existing interlock. Restart to reload the profile. Preview is synthetic/sparse observation only; HMD/FFB UNTESTED.

Existing validated profiles can be tuned without a new capture: `DaytonaWheelCalibrate --tune-response source-profile.txt new-profile.txt steering gas brake` (selected) or `--tune-native-response` (native). The tool reads one bounded source snapshot, validates it against the matching production parser, replaces only the unique response option (or appends it), revalidates and creates a new file exclusively in binary mode, preserving untouched CRLF bytes on Windows. It never rewrites the source, changes measured endpoints, selects devices or proves physical rearm. Keep the original profile for rollback and restart with the new file. Run `--preview` / `--preview-native` and `--check-rearm` as applicable before physical tests.

When hand-editing a profile, separate each `response_curve` value and the following option with whitespace. Tuning refuses joined tokens such as `1pedals_release_rearm` without creating a file, even if the existing loader can read them.

### Paired response comparison (ITER134)

Before launching a tuned selected profile, run `DaytonaWheelCalibrate --compare-response wheel.tsv before.txt after.txt`. Both profiles must match the exact trace identity, measured endpoints, axis/button assignments, deadzones, saturation and all rearm settings. Each valid row shows the two actual cabinet mappings and independent first-poll admission reasons/masks from the production selected state. Loss or invalid capability rows use NA rather than pretending neutral values were mapped. The summary counts observed changed ADC rows and newly blocked/eligible observations; sparse rows are not a chronological recovery or torque test. For native profiles, `--compare-native-response before.txt after.txt` sweeps all 193 possible raw cabinet ADC values through both actual native mappers; it is synthetic, not a physical travel measurement. No files or live game settings are changed.

The actual game's immutable selected/native profile loader now writes one `DaytonaVR loaded input response: selected|native ...` line for a valid explicit profile. Compare the captured verbose log to `--describe-response profile.txt` or `--describe-native-response native-profile.txt` from the packaged calibrator. The shared locale-independent descriptor proves which exponents were parsed, not live input admission, physical calibration, or a force effect. Invalid profiles retain the existing safe-disabled diagnostic; a missing optional profile retains the native default path.

Capture mode now preflights the descriptor against the copied profile and writes `input-response.txt` after the game exits. `AGREES_LOADED_EXPONENTS` requires one exact runtime line and an intact copied profile; other states distinguish unobserved, incomplete, ambiguous, mismatch and profile changed. This is an operator diagnostic only; retain the raw verbose log and profile SHA256.

### F11 selected input observation (ITER135)

A calibrated game XR session optionally registers the additive `DaytonaVRSetWheelReader` ABI from the executable. F11 reads a single nonblocking preview of the actual selected DirectInput cabinet state: mapped ADC S/G/B values (32..224), or an explicit waiting/loss/expiry/rearm reason, with unmet paddle/steering/gas/brake/shifter conditions. Native input, missing ABI, lock contention and settings-only XR are not live selected ADC observations. It never consumes paddle transitions, commits expiry, opens another device, writes a profile or produces torque. Stop retires the reader and joins the XR owner before unload. This is a sampled software observation, not actual gear latch, delivered force, physical rotation or hardware acceptance. `FFB: NOT ENABLED` remains visible. HMD/FFB UNTESTED.

The final ITER135 telemetry ABI is v2 (32 bytes). It carries remaining source lifetime, including the oldest unconsumed gearbox edge, rather than renewing a lease on the renderer. The renderer starts its local clock before the host callback and clears expired values. A lease expiring during image preparation suppresses that quad transaction after balancing an acquired image. The released-image cache compares visible fields, not renewed lease duration. No stale ADC value is intentionally resubmitted. This is still software evidence; the compositor's physical presentation and any later source changes are not observable here.

The released diagnostic image is checked again immediately before both settings-only and game `xrEndFrame` submissions. On a multi-layer runtime an expired wheel quad is omitted without withdrawing a separately valid atomic stereo projection; on an exclusive menu frame it is omitted and the next frame can recover with an unobserved row. An already executing `xrEndFrame` cannot be retracted. Windows WARP fixtures exercise expiry after menu release and during game-eye release without artificial sleeps.

ITER136 extends the optional wheel ABI to v3 (40 bytes). `LAST GEAR` is the actual committed Daytona emulation gearbox read (neutral or 1–4), not inferred from button levels. Debugger reads never publish. Reset/postload/pause/resume/exit clear it; selected generation mismatch, contention, or a 250 ms callback age suppresses it independently of ADC freshness. The XR image cache and final layer admission compare the visible latch; an expired latch drops the old quad, not a separately valid stereo projection. This is software evidence only, not physical shifter or FFB validation.

The packaged DaytonaDriveCheck now also emits `gear_latch_read` records from actual committed A3 timeline callbacks, using the pinned arcade code mapping (0/2/1/6/5). It retains row, lifecycle epoch, emulated timestamp, encoded value and origin (native/selected/safe neutral); unsupported code/source combinations are reported as UNKNOWN, never inferred as a gear or shift. No change to raw timeline or motor protocol.

ITER137 samples the selected ADC and committed gear evidence under one selected-generation lock; the optional gear lock is nonblocking, with the production timestamp taken under the selected lock. The packaged DriveCheck adds `gear_latch_pair` for adjacent valid A3 callbacks within the same lifecycle and source, retaining both rows and exact emulated elapsed time (0 = neutral). Invalid values, source changes and lifecycle changes break the pair; equal observations remain visible. Pairs are not physical shifts or motor evidence.

ITER138 registers the same read-only EXE wheel callback in the camera-free settings path (`-Mode VRMenu`; use the launcher with lawful ROM and selected wheel profile). This mode still starts the original game and uses its existing DirectInput owner; no camera profile, scene subscription, eye swapchains or recenter is required. The F11 diagnostic row can show selected mapped ADC, admission and last committed gear, with the same lifetime and generation checks. Native input and absent observations remain unobserved; no new device writes or FFB.

The native MAME binding path now also reports a committed logical gear independently of selected ADC. The F11 row says `NATIVE ADC UNKNOWN LAST GEAR`; no selected axes, device identity or physical shifter position is inferred. The existing gearbox commit caller, lifecycle clears and 250 ms gear lease are reused, with mode and generation matching and invalid profiles suppressed. ABI v3 layout is unchanged; older renderer builds may reject the new native-with-gear observation rather than interpret it. Use matched package components.

ITER139 exposes the actual committed native main-board ADC channel returns in F11, including optional native response calibration. All three channels must have been individually read in the same source mode within the 250 ms wall-clock lease. The oldest channel limits the display duration; these are last reads, not simultaneous hardware samples. Mixed source, invalid calibration, chronology reversal, reset, pause, postload and exit clear observations. Gear remains independently leased. Native raw values 0–255 and calibrated values 32–224 are distinct from explicitly selected device admission. The ABI v3 layout is unchanged; new additive states are rejected by older renderers. No physical input availability, torque or headset acceptance is implied.

The original emulation pause/resume/exit callbacks now also gate the combined committed evidence owner. A paused native menu displays PAUSED, resume requires new reads, and FINISHED is terminal even if a later clear or resume is requested. No changes to native MAME gameplay bindings, selected DirectInput admission or force output.

ITER140 orders the diagnostic pause/exit fence before selected-provider revocation and resumes the provider before reopening committed evidence. A selected sample still fresh during the transition cannot appear live in F11 once the evidence owner has suspended. The original ADC callback retains its committed-only trace and diagnostic publication; the native integration check now tests the actual scope and order, rather than the prior one-line formatting.

ITER140 distinguishes actual native invalid-calibration ADC callbacks from missing input in F11 (`NATIVE CAL INVALID`), without presenting the fallback values as live axes. The status expires independently from gear and is cleared by valid new observations or lifecycle boundaries. Contended committed evidence reads fail closed instead of exposing a selected sample during a pause fence. The packaged DaytonaDriveCheck additionally emits `cabinet_adc_set` for same-source A0/A1/A2 last-read sets within a single lifecycle, with exact source rows and span strictly below 250 ms in emulated time. These are not simultaneous input samples or proof of the F11 wall-clock lease, physical wheel state or torque. Safe-neutral and out-of-contract calibrated rows break the set.

ITER141 preserves unchanged committed A0–A3 callback observations at a 200 ms emulated-time heartbeat, independently per channel. Source changes fence all three ADC caches; lifecycle markers fence ADC and gear. No rows are generated by a timer, and the existing M2DRIVETIMELINE4 format and 65,536-row limit remain. Captures may reach the limit sooner. The packaged DaytonaDriveCheck emits `command_cabinet_adc_set` only for three valid same-source ADC observations preceding an actual C callback, all younger than 250 ms in emulated time; source rows and oldest age are explicit. This is chronology, not causal attribution or proof of torque, physical input or F11 host-clock freshness. A malformed selected profile cannot mask committed PAUSED/FINISHED status in F11. No force output change.

The companion diagnostic visitor runs for every profile and admission state, including invalid and expired selected samples; the committed owner may report PAUSED/FINISHED but cannot publish gear for a non-fresh selected sample. Contention remains unobserved, and gameplay reads are unchanged.

ITER142: actual timeline source changes re-arm A3 recording (only the next committed gearbox callback, never a fabricated row). DaytonaDriveCheck emits `marker_input_context` for C commands and V camera markers, with independent strict <250 ms emulated ADC and gear ages, exact row references and explicit COMPATIBLE/INDEPENDENT/ADC_ONLY/GEAR_ONLY labels. A known ADC source change or invalid ADC breaks joint evidence until another valid gear read; native ADC 0/1 is compatible only with native gear 0, selected ADC 2 only with selected gear 2. Safe-neutral gear is independent only. Raw reports remain available. F11 native ADC checks chronology before clearing a changed source, preventing a reversed timestamp from seeding a new calibrated set. No physical simultaneity or torque inference; unchanged ABI and gameplay.

The actual generated MAME gear callback uses source 0 for native gear bindings even with a fresh selected analog-only profile. `MIXED_BINDINGS` distinguishes this observed combination from fully selected source 2. An A3 source-3 safe-neutral observation revokes any retained selected ADC set even if A0–A2 were not called during the loss; the producer re-arms all three axes and records the next actual A3 loss again after any recovery, without synthetic rows. This does not revoke independently observed native ADC or alter gameplay input.

ITER143: production `M2DRIVETIMELINE5` adds a `G` boundary at actual committed explicit selected-wheel reads (channel = admission generation, value = 0, source 2 live / 3 nonfresh). The first observed generation, changed generation, freshness transition and first observation after lifecycle all fence ADC/gear caches, even for identical returned values. A generation outside the unsigned trace field fails closed; no synthetic A or motor row. `DaytonaDriveCheck` accepts versions 1–5 and revokes cabinet evidence at G without closing an original drive command. Native input and gameplay output unchanged; raw rows retain their original meanings.

The packaged inspector emits a `selected_generation` row index for matching stderr admission and trace callbacks. Adjacent A3 pairs also use an independent cabinet fence counter covering G and all L events, including pause/resume that do not change the emulated clock epoch. Motor command grouping remains unchanged.

ITER144: F11 selected-wheel telemetry distinguishes `POLL ADC` (admitted provider sample) from `GAME ADC` (three actual committed MAME channel returns in the same current selected admission generation). The oldest committed callback and current provider admission independently bound the display lease. Disconnect/reconnect, lifecycle, invalid values and reversed chronology cannot reuse stale axes. Additive ABI v3 state 20, layout unchanged; old receivers reject the new state. No extra DirectInput ownership, synthetic callbacks, input mutation or force output.

Selected gear remaining life is capped by the same admitted provider poll/journal lease. The receiver can degrade GAME ADC to receiver-only state 21 (`GAME ADC UNKNOWN LAST GEAR`) when the oldest game ADC callback expires first; the gear is removed at its own bounded deadline. The renderer never substitutes provider axes for expired game axes or extends a foreign clock lease. Pixel cache keys distinguish these states.

### Selected wheel after focus loss

DirectInput can report loss in `GetDeviceState` even when `Poll` succeeded
or returned `DI_NOEFFECT`. On that read error (`DIERR_INPUTLOST`), the
game revokes the selected wheel before trying to reacquire it once. The failed
read cannot supply cabinet input. MAME's selected-device button/axis cache is
cleared and hats return to the unpressed state. A later successful poll of the
same device must satisfy any configured pedal/steering/shifter rearm checks.
The ordinary native and probe-only acquisition paths do not change. This does
not rescan for a new USB identity or enable force effects.

To check on Windows: drive with the selected profile, switch focus and return,
then release the configured controls and select a gear again. Check that the
cabinet does not repeat the old gear or throttle; capture the game and control
observations separately from any motor tests. The scripted provider regression
covers this return-code sequence, not physical MOZA reconnect or FFB.

The joystick normalizer accepts full signed 32-bit driver ranges in either
direction without wrapping the range or offset before conversion. Ordinary
16-bit ranges retain the original rounding and clamp. This removes a possible
center-to-end-stop jump; it does not assume what range your wheel advertises.
