#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Patch exact upstream MAME 0.289 only; no proprietary APK code."""
import argparse
import hashlib
from pathlib import Path

BLOB = "3a5bfa51ba81eb226544aaede07f887801c44a2c"
def git_blob(data):
    return hashlib.sha1(f"blob {len(data)}\0".encode()+data).hexdigest()

def instrument(original):
    if git_blob(original)!=BLOB:
        raise ValueError("Expected exact MAME 0.289 model2_v.cpp; no fuzzy patch")
    s=original.decode("utf-8")
    edits=[
      ('#include "model2.h"', '#include "model2.h"\n#include "model2vr_scene_tap.hpp"'),
      ('\t/* if we have nothing to render, bail */\n\tif (raster->poly_list_index == 0)\n\t\treturn;',
       '\t/* if we have nothing to render, bail */\n\tif (raster->poly_list_index == 0)\n\t\treturn;\n\n\tmodel2vr_mame::SceneFrame model2vr_trace(m_screen->frame_number(), m_crtc_xoffset, m_crtc_yoffset, cliprect.left(), cliprect.top(), cliprect.right(), cliprect.bottom());'),
      ('\t\t\t\t\t\t/* project and render */\n\t\t\t\t\t\tmodel2_3d_project(poly);',
       '\t\t\t\t\t\tmodel2vr_trace.PolygonBeforeProjection(*poly, z, window);\n\t\t\t\t\t\t/* project and render */\n\t\t\t\t\t\tmodel2_3d_project(poly);'),
      ('\tm_renderer->wait("End of frame");',
       '\tm_renderer->wait("End of frame");\n\tmodel2vr_trace.Finish();'),
    ]
    for old,new in edits:
        if s.count(old)!=1:
            raise ValueError("Upstream anchor mismatch")
        s=s.replace(old,new)
    return s.encode("utf-8")

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("mame_root",type=Path)
    ap.add_argument("--apply",action="store_true")
    a=ap.parse_args()
    target=a.mame_root/"src/mame/sega/model2_v.cpp"
    output=instrument(target.read_bytes())
    header=target.with_name("model2vr_scene_tap.hpp")
    if header.exists():
        raise SystemExit("Refusing to overwrite existing scene tap header")
    if a.apply:
        header.write_bytes(Path(__file__).with_name("model2vr_scene_tap.hpp").read_bytes())
        try:
            target.write_bytes(output)
        except Exception:
            header.unlink()
            raise
    print("APPLIED" if a.apply else "CHECK PASS: exact MAME 0.289")
if __name__=="__main__": main()
