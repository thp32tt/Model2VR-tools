#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Apply the exact MAME 0.289 Daytona Windows bridge, scene and drive taps."""
import argparse
from pathlib import Path
from apply_scene_tap import instrument, instrument_header, git_blob
from apply_drive_trace import instrument as instrument_drive
WINMAIN_BLOB="6d2b493a515d54a9d71287728ef3d790a23995e1"
def replace_once(text,old,new):
    if text.count(old)!=1:
        raise ValueError("Daytona bridge anchor mismatch")
    return text.replace(old,new)
def patch_winmain(original):
    if git_blob(original)!=WINMAIN_BLOB:
        raise ValueError("Expected exact MAME 0.289 winmain.cpp")
    s=original.decode("utf-8")
    s=replace_once(s,"int main(int argc, char *argv[])\n{",
        '#include "../../mame/sega/daytona_bridge_client.hpp"\n\nint main(int argc, char *argv[])\n{')
    return replace_once(s,"std::vector<std::string> args = osd_get_command_line(argc, argv);",
        'std::vector<std::string> args = osd_get_command_line(argc, argv);\n'
        '\tif (args.size()==1) { args.emplace_back("daytona"); args.emplace_back("-joystick"); }\n\tmodel2vr_mame::DaytonaBridgeScope daytona_vr(args.size()>1 && args[1]=="daytona");').encode()
def patch_video(original):
    s=instrument(original).decode()
    s=replace_once(s,'#include "model2vr_scene_tap.hpp"',
        '#include "model2vr_scene_tap.hpp"\n#ifdef _WIN32\n#include "daytona_bridge_client.hpp"\n#endif')
    return replace_once(s,"\tmodel2vr_trace.Finish();",
        '\tmodel2vr_trace.Finish();\n#ifdef _WIN32\n'
        '\tif (std::string_view(machine().system().name) == "daytona")\n'
        '\t\tmodel2vr_mame::DaytonaBridge().Forward(screen.frame_number());\n#endif').encode()
def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("mame_root",type=Path);ap.add_argument("--apply",action="store_true")
    a=ap.parse_args()
    sega=a.mame_root/"src/mame/sega"
    win=a.mame_root/"src/osd/windows/winmain.cpp"
    source={sega/"model2_v.cpp":patch_video,sega/"model2.h":instrument_header,
            sega/"model2.cpp":instrument_drive,win:patch_winmain}
    original={p:p.read_bytes() for p in source}
    patched={p:fn(original[p]) for p,fn in source.items()}
    names=("model2vr_scene_tap.hpp","model2vr_geometry_source.hpp","model2vr_material.hpp",
           "daytona_scene_mailbox.hpp","model2vr_drive_trace.hpp","daytona_bridge_abi.h",
           "daytona_bridge_convert.hpp","daytona_bridge_client.hpp")
    headers={sega/n:Path(__file__).with_name(n).read_bytes() for n in names}
    if any(p.exists() for p in headers):
        raise ValueError("Refusing to overwrite existing bridge headers")
    if a.apply:
        created=[]
        try:
            for p,data in headers.items():
                with p.open("xb") as f:
                    created.append(p);f.write(data)
            for p,data in patched.items():p.write_bytes(data)
        except Exception:
            for p,data in original.items():p.write_bytes(data)
            for p in created:p.unlink()
            raise
    print("APPLIED" if a.apply else "CHECK PASS: pinned Daytona Windows bridge")
if __name__=="__main__":main()
