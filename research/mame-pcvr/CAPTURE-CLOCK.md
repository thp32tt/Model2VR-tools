# Desktop capture clock test (based on 5642b90)

Extract the complete Windows x64 artifact in a clean folder. Run
**00-CAPTURE-DAYTONA.bat** (desktop only; not VR or FFB). Paste the existing folder containing your own
matching ROM ZIPs, or press Enter for the package's roms directory. There
is no ROM download and no change to the machine's execution policy. The
batch starts the PowerShell launcher in a separate process.

Keep the ROM and timed capture paths (including the BAT's package folder)
free of semicolons (`;`). MAME splits even quoted paths there. The launcher
stops before the audit in this case, without writing a new audit or capture.

If the packaged desktop BAT reaches the ROM audit and MAME returns a
failure code, look beside the BAT for the new **daytona-rom-audit-*.txt**
named on screen. The report includes the package revision, audit exit
code and up to 32 distinct filename/status/device findings, not the
ROM path, full console log or any ROM data. Zero recognized entries is
not a pass. This is a preflight failure, not a game session: no capture
folder is created. If saving fails, copy the on-screen audit before
closing. Verification-only runs do not create this report.

For this build's `daytona` audit, `NOT FOUND (model1io)` identifies an I/O
board dependency. If your own set is split, keep `model1io.zip` beside
`daytona.zip` and select their folder, not a ZIP. A complete combined set
does not require an extra archive. The audit checks the board's BIOS
variants, not just the boot selection. `INCORRECT LENGTH` or
`INCORRECT CHECKSUM` means a file was found but did not match.

Enter cockpit early and let MAME exit normally at game time 120 s. Camera
and drive recording start at 30 s, using every 60th eligible parse for the
camera, not a fixed wall-clock sampling rate. Preserve the capture-* folder
locally. For diagnosis, share drive-terminal.txt, drive-agreement.txt,
camera-drive-links.txt, camera-terminal.txt, camera-agreement.txt and, on failure, the line
containing "Daytona capture clock fault" from game-verbose.log. Do not share
ROMs, snapshots or other game data.

Only this desktop BAT preset requires a final drive EXIT row at or after
game second 120, with its row number matching the checked native count.
An exit at 119.x s is partial even if the camera and process look normal.
A **camera sample at 119 s is fine** when the drive ends at 120 s or later.
Use the final clock segment after any reset or load, not the maximum
timestamp or the requested duration in capture-exit.txt. Keep partial
captures and retry without closing the game early. This check does not
identify the reason for exit or change manual or custom capture durations.

For a linked capture, the camera must also report SEALED_PREFIX
and AGREES_SEALED_METADATA, and at least two camera observations must match the
drive by exact parse ID and time. The BAT also requires one linked camera
sample at game second 90 or later (the last third of this preset) in the
drive-clock segment ending at normal exit. A reset or postload starts a
new segment even at an unchanged timestamp. A pause does not reset this
clock. camera-drive-links.txt stores exit_segment_camera as parse, seconds
and attoseconds separated by tabs; NONE means no marker in the exit
segment, UNKNOWN means unusable or unsupported evidence. This is separate
from structural linkage. Keep partial runs. These checks do not certify
uninterrupted camera coverage, cockpit identity, calibrated geometry, or
any particular parse rate.

For a complete v6 join, the launcher also compares the number of camera
lifecycle changes between successive markers. Each reset or postload and
each change of the paused state restarts camera sampling; repeated pause
notifications do not. The first linked sample is the anchor, not an
assumption that recording started in epoch one. The ordinary --inspect
report is unchanged; --inspect-linked adds the per-parse steps. An
EPOCH_MISMATCH means the two traces contradict each other despite matching
IDs and times. Keep both files. No linked callback state or automatic
majority-run report is promoted for that case. Partial and legacy links
retain their original meaning; this is not a test of physical continuity.

The desktop BAT additionally checks that the drive board has at least one
recorded read and one recorded write in that final clock segment. Camera
markers, terminal exit, cabinet input and port callbacks are not bus I/O.
drive-agreement.txt keeps the original structural status; exit_segment_io
adds raw read and write counts separated by a tab. UNKNOWN is not zero.
Keep the original folder if either count is missing: the camera evidence
can still be useful, and plugging in a wheel is not a fix for this check.
The counts say nothing about physical input, torque or callback causality.

If using a physical shifter or paddles, check each shift with the game in
view. If shifting also changes the camera, check MAME's VR1-VR4 view
bindings for a shared button. No device mapping is assumed or changed.

## Camera evidence (no automatic camera selection)

The BAT requires the complete package manifest and revision before the ROM
audit. Brackets in the package path are literal. Keep the generated
camera-candidates.txt with your other reports. Its first five columns still
describe exact view and focus matches, mixed records and absences. Rows
are now ordered by selected polygon count, not by match count alone.

camera-majority-runs.txt lists adjacent native samples in which the exact
same view and focus own a strict majority of scene polygons. Failed
majorities, changes of key or camera epoch and unexpected parse spacing
split runs. First parse and group identify the unrounded observed key;
do not type a rounded focus into a profile. A run neither chooses a camera
nor certifies any unsampled frames. Offline syntax:
DaytonaCameraCheck --majority-runs camera.tsv 60 (use the actual sampling
interval for a non-default capture).

Keep the original camera.tsv and use the checker-generated profile rather
than retyping focus values. Trace and profile fields require whitespace
between numbers: a missing separator between two decimals can otherwise
look like a different vertical focus. A rejected trace is not a camera
measurement. Preserve the original instead of guessing the missing value.

- selected_polygons counts the object's polygons only in fully matched
  records. A mixed key contributes zero for that record.
- scene_polygons_on_matches counts all scene polygons on those same
  observations. all_scene_polygons includes every record in the selected
  capture or epoch. majority_records counts strict majorities.
- A frequent overlay can outnumber the main view; a dense view can also
  be wrong. These counts measure neither pixel coverage nor cockpit identity.

For a VR capture with an explicit, unchanged camera profile, compare
camera-match.txt (metadata) with camera-depth-envelope.txt (nominal
depth). A MATCH can still put everything behind the viewer. The live
stereo path checks the actual submitted triangles against each eye's
depth planes. If an eye has no possible depth contribution, no game pair
is submitted and the scene status is SCENE: DEPTH CLIPPED. Crossing
triangles are preserved. The exclusive menu checks metadata only.
Passing this test is not proof of visible pixels or a calibrated camera.

## Clock and capture changes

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
