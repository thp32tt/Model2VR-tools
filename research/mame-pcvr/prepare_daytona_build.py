#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Prepare exact upstream MAME for a one-game Daytona executable."""
import argparse
import re
import subprocess
import sys
from pathlib import Path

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
    command=[sys.executable,str(Path(__file__).with_name("apply_daytona_bridge.py")),str(root)]
    if a.apply:
        command.append("--apply")
    subprocess.run(command,check=True)
    if a.apply:
        with dst.open("x",encoding="utf-8",newline="\n") as f:f.write(data)
    print("Daytona-only filter:",len(data.splitlines())-3,"excluded sibling drivers")
if __name__=="__main__":main()
