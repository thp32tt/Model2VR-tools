#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Patch exact upstream MAME 0.289 only; no proprietary APK code."""
import argparse
import hashlib
from pathlib import Path

BLOB = "3a5bfa51ba81eb226544aaede07f887801c44a2c"
HEADER_BLOB = "fb59a4585caf0f53174a31f96fbda2d91a71747d"
def git_blob(data):
    return hashlib.sha1(f"blob {len(data)}\0".encode()+data).hexdigest()

def instrument_header(original):
    if git_blob(original)!=HEADER_BLOB:
        raise ValueError("Expected exact MAME 0.289 model2.h")
    s=original.decode("utf-8")
    edits=[
        ('#include <algorithm>', '#include <algorithm>\n#include "model2vr_geometry_source.hpp"'),
        ('struct model2_state::polygon\n{', 'struct model2_state::polygon\n{\n\tmodel2vr_mame::GeometrySource model2vr_source{};'),
        ('struct model2_state::raster_state\n{', 'struct model2_state::raster_state\n{\n\tmodel2vr_mame::GeometrySource model2vr_active_source{};'),
    ]
    for old,new in edits:
        if s.count(old)!=1:
            raise ValueError("Header anchor mismatch")
        s=s.replace(old,new)
    return s.encode("utf-8")

def instrument(original):
    if git_blob(original)!=BLOB:
        raise ValueError("Expected exact MAME 0.289 model2_v.cpp; no fuzzy patch")
    s=original.decode("utf-8")
    edits=[
      ('u32 *model2_state::geo_object_data(geo_state *geo, u32 opcode, u32 *input)\n{\n\traster_state *raster = geo->raster;',
       'u32 *model2_state::geo_object_data(geo_state *geo, u32 opcode, u32 *input)\n{\n\traster_state *raster = geo->raster;\n\tmodel2vr_mame::GeometryScope model2vr_scope(raster->model2vr_active_source, model2vr_mame::GeometrySource::Object(geo->focus.x, geo->focus.y, geo->matrix), raster->cur_command == 0);'),
      ('u32 *model2_state::geo_direct_data(geo_state *geo, u32 opcode, u32 *input)\n{\n\traster_state *raster = geo->raster;',
       'u32 *model2_state::geo_direct_data(geo_state *geo, u32 opcode, u32 *input)\n{\n\traster_state *raster = geo->raster;\n\tmodel2vr_mame::GeometryScope model2vr_scope(raster->model2vr_active_source, model2vr_mame::GeometrySource::Direct(), raster->cur_command == 0);'),
      ('polygon *poly = &raster->poly_list[raster->poly_list_index++];',
       'polygon *poly = &raster->poly_list[raster->poly_list_index++];\n\t\t\tpoly->model2vr_source = raster->model2vr_active_source;'),
      ('#include "model2.h"', '#include "model2.h"\n#include "model2vr_scene_tap.hpp"'),
      ('\t/* if we have nothing to render, bail */\n\tif (raster->poly_list_index == 0)\n\t\treturn;',
       '\t/* if we have nothing to render, bail */\n\tif (raster->poly_list_index == 0)\n\t\treturn;\n\n\tmodel2vr_mame::SceneFrame model2vr_trace(m_screen->frame_number(), m_crtc_xoffset, m_crtc_yoffset, cliprect.left(), cliprect.top(), cliprect.right(), cliprect.bottom());\n\tmodel2vr_trace.Materials(m_palram.get(), m_colorxlat.get(), m_lumaram.get(), m_gamma_table, m_textureram0.begin(), m_textureram0.bytes(), m_textureram1.begin(), m_textureram1.bytes());'),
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
    driver_header=target.with_name("model2.h")
    original=target.read_bytes()
    original_header=driver_header.read_bytes()
    output=instrument(original)
    header_output=instrument_header(original_header)
    names=("model2vr_scene_tap.hpp","model2vr_geometry_source.hpp","model2vr_material.hpp")
    headers={target.with_name(n):Path(__file__).with_name(n).read_bytes() for n in names}
    if any(p.exists() for p in headers):
        raise SystemExit("Refusing to overwrite existing scene tap headers")
    if a.apply:
        created=[]
        try:
            for path,data in headers.items():
                with path.open("xb") as out:
                    created.append(path)
                    out.write(data)
            driver_header.write_bytes(header_output)
            target.write_bytes(output)
        except Exception:
            target.write_bytes(original)
            driver_header.write_bytes(original_header)
            for path in created:
                path.unlink()
            raise
    print("APPLIED" if a.apply else "CHECK PASS: exact MAME 0.289")
if __name__=="__main__": main()
