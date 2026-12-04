#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Optional read-only drive-board event instrumentation for exact MAME 0.289."""
import argparse
import hashlib
from pathlib import Path

BLOB = "899828e6092c2aae0ed6d8d4d6f10f27bd10fb57"

def instrument(original):
    if hashlib.sha1(f"blob {len(original)}\0".encode()+original).hexdigest()!=BLOB:
        raise ValueError("Expected exact MAME 0.289 model2.cpp")
    s=original.decode("utf-8")
    for old,new in [
        ('#include "model2.h"', '#include "model2.h"\n#include "model2vr_drive_trace.hpp"'),
        ('void model2_state::drive_board_w(u8 data)\n{',
         'void model2_state::drive_board_w(u8 data)\n{\n'
         '\tconst auto model2vr_time = machine().time();\n'
         '\tmodel2vr_mame::RecordDriveEvent(machine().system().name, model2vr_mame::DriveSource::MainCommand, data, model2vr_time.seconds(), model2vr_time.attoseconds());'),
        ('void model2_state::driveio_port_w(u8 data)\n{',
         'void model2_state::driveio_port_w(u8 data)\n{\n'
         '\tconst auto model2vr_time = machine().time();\n'
         '\tmodel2vr_mame::RecordDriveEvent(machine().system().name, model2vr_mame::DriveSource::BoardPortD, data, model2vr_time.seconds(), model2vr_time.attoseconds());'),
    ]:
        if s.count(old)!=1:
            raise ValueError("Upstream drive-board anchor mismatch")
        s=s.replace(old,new)
    return s.encode("utf-8")

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("mame_root",type=Path)
    ap.add_argument("--apply",action="store_true")
    a=ap.parse_args()
    target=a.mame_root/"src/mame/sega/model2.cpp"
    header=target.with_name("model2vr_drive_trace.hpp")
    original=target.read_bytes()
    patched=instrument(original)
    if header.exists():
        raise SystemExit("Refusing to overwrite existing drive trace header")
    if a.apply:
        with header.open("xb") as f:
            try:
                f.write(Path(__file__).with_name(header.name).read_bytes())
            except Exception:
                f.close()
                header.unlink()
                raise
        try:
            target.write_bytes(patched)
        except Exception:
            target.write_bytes(original)
            header.unlink()
            raise
    print("APPLIED" if a.apply else "CHECK PASS: exact MAME 0.289 drive board")

if __name__=="__main__":
    main()
