#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare exact upstream MAME for a one-game Daytona executable."""
import argparse
import re
import subprocess
import sys
from pathlib import Path

# The pinned 0.289 Windows OSD uses these SDK declarations but the current
# UCRT64 import archives omit two PROPERTYKEYs and the PCM GUID at link time.
# Public ABI constants from mingw-w64 mmdeviceapi.h and libsrc/ksuser.c.
# Keep WASAPI enabled; selectany allows SDK-provided definitions to coexist.
AUDIO_HELPER_BLOB = "6f4bd043f5070c9fc97b99644f1817fa4507ca77"
AUDIO_ANCHOR = "#include <functiondiscoverykeys_devpkey.h>\n"
AUDIO_COMPAT = """#if defined(__MINGW32__)
// Public Windows SDK identifiers; no runtime audio policy change.
EXTERN_C const PROPERTYKEY DECLSPEC_SELECTANY PKEY_AudioEngine_DeviceFormat =
    {{0xf19f064d,0x082c,0x4e27,{0xbc,0x73,0x68,0x82,0xa1,0xbb,0x8e,0x4c}},0};
EXTERN_C const PROPERTYKEY DECLSPEC_SELECTANY PKEY_AudioEndpoint_PhysicalSpeakers =
    {{0x1da5d803,0xd492,0x4edd,{0x8c,0x23,0xe0,0xc0,0xff,0xee,0x7f,0x0e}},3};
EXTERN_C const GUID DECLSPEC_SELECTANY KSDATAFORMAT_SUBTYPE_PCM =
    {0x00000001,0x0000,0x0010,{0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
#endif
"""

def patch_audio_helper(original):
    from apply_scene_tap import git_blob
    normalized = original.replace(b"\r\n", b"\n")
    if git_blob(normalized) != AUDIO_HELPER_BLOB:
        raise ValueError("Expected exact MAME 0.289 mmdevice_helpers.cpp")
    text = normalized.decode("utf-8")
    if text.count(AUDIO_ANCHOR) != 1:
        raise ValueError("Daytona WASAPI compatibility anchor mismatch")
    return text.replace(AUDIO_ANCHOR, AUDIO_ANCHOR + "\n" + AUDIO_COMPAT).encode("utf-8")

def make_filter(text):
    source=None
    drivers=[]
    for raw in text.splitlines():
        line=raw.split("//",1)[0].strip()
        if line.startswith("@source:"):
            source=line.split(":",1)[1].strip()
            continue
        if source=="sega/model2.cpp" and re.fullmatch(r"[a-z0-9_]+",line):
            drivers.append(line)
    if drivers.count("daytona")!=1 or len(set(drivers))!=len(drivers) or len(drivers)<2:
        raise ValueError("Pinned model2 driver inventory did not match")
    return "sega/model2.cpp\nsega/model2_m.cpp\nsega/model2_v.cpp\n"+"\n".join("-"+n for n in drivers if n!="daytona")+"\n"

def main():
    p=argparse.ArgumentParser()
    p.add_argument("mame_root",type=Path);p.add_argument("--apply",action="store_true")
    a=p.parse_args()
    root=a.mame_root.resolve()
    dst=root/"src/mame/daytonavr.flt"
    data=make_filter((root/"src/mame/mame.lst").read_text(encoding="utf-8"))
    if dst.exists():
        raise ValueError("Refusing to overwrite existing filter")
    audio = root / "src/osd/modules/sound/mmdevice_helpers.cpp"
    audio_original = audio.read_bytes()
    audio_patched = patch_audio_helper(audio_original)
    command=[sys.executable,str(Path(__file__).with_name("apply_daytona_bridge.py")),str(root)]
    if a.apply:
        command.append("--apply")
    if a.apply:
        # The independent bridge applies transactionally. Prepare the audio
        # compatibility change and filter first; roll them back if it fails.
        created = False
        try:
            with dst.open("x", encoding="utf-8", newline="\n") as f:
                created = True
                f.write(data)
            audio.write_bytes(audio_patched)
            subprocess.run(command, check=True)
        except Exception:
            audio.write_bytes(audio_original)
            if created:
                dst.unlink()
            raise
    else:
        subprocess.run(command, check=True)
    print("Daytona-only filter:",len(data.splitlines())-3,"excluded sibling drivers")
if __name__=="__main__":main()
