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
