# Desktop capture clock test (based on 5642b90)

Extract the complete Windows x64 artifact in a clean folder. Run
**00-CAPTURE-DAYTONA.bat** (desktop only; not VR or FFB). Paste the existing folder containing your own
matching ROM ZIPs, or press Enter for the package's roms directory. There
is no ROM download and no change to the machine's execution policy. The
batch starts the PowerShell launcher in a separate process.

Enter cockpit early and let MAME exit normally at game time 120 s. Camera
and drive recording start at 30 s, using every 60th eligible parse for the
camera, not a fixed wall-clock sampling rate. Preserve the capture-* folder
locally. For diagnosis, share drive-terminal.txt, drive-agreement.txt,
camera-drive-links.txt, camera-terminal.txt, camera-agreement.txt and, on failure, the line
containing "Daytona capture clock fault" from game-verbose.log. Do not share
ROMs, snapshots or other game data.

The BAT reports a linked capture only after the drive records a normal exit
at or after second 119 with matching metadata, the camera reports SEALED_PREFIX
and AGREES_SEALED_METADATA, and at least two camera observations match the
drive by exact parse ID and time. A single matching marker or a failed
camera write is not success. These checks do not certify uninterrupted
camera coverage, calibrated geometry, or any particular parse rate.

If using a physical shifter or paddles, check each shift with the game in
view. If shifting also changes the camera, check MAME's VR1-VR4 view
bindings for a shared button. No device mapping is assumed or changed.

## What changed

The previous producer combined CPU-local and timer readings returned by
MAME's running_machine::time(). A CPU handoff within a slice can thus look
like a rewind. The rejected callback was absent from the failing trace, so
this mechanism is plausible, not proven for that run. MAME 0.289
src/emu/schedule.cpp maintains m_basetime separately, saves/restores it,
and advances it at scheduler slice boundaries. The bridge adds a read-only
getter in the exact pinned schedule.h. It changes neither the execution
schedule nor game/VR behavior. The v6 unified timeline, camera observations
and camera-to-drive joins now use this common emulated slice base. The row
number, not a guessed cycle offset, orders events inside the same slice.
Do not use equal timestamps to infer simultaneous physical inputs. An
unexpected base rewind still terminates capture and now logs the rejected
callback. Explicit reset/postload are still the only rewind boundaries.

v6 raises the unified trace bound from 65,536 to 524,288 rows and the checker
budget from 8 to 64 MiB. Other traces and historical v1-v5 checker bounds
are unchanged. DaytonaDriveCheck reads v1-v6. The native wheel calibration
exporter accepts v3-v6 with explicit raw endpoint row labels; it does not
infer wheel travel from an ordinary race. No FFB or HMD result is
implied. A synthetic 60-parse/s test expects 216,091 rows with the normal
exit and 90 matching camera markers. Real parse counts can vary.
