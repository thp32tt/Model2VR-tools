#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read complete, bounded local diagnostic scene frames. No metric claim."""
import math
from dataclasses import dataclass

@dataclass(frozen=True)
class Polygon:
    bucket: int
    window: int
    luma: int
    lod: int
    texture: tuple
    viewport: tuple
    center: tuple
    vertices: tuple

@dataclass(frozen=True)
class Frame:
    number: int
    crtc: tuple
    clip: tuple
    polygons: tuple

def read_frames(lines):
    frame=None
    polygons=[]
    pending=None
    verts=[]
    for row in lines:
        if len(row)>1024 or not row.endswith("\n"):
            raise ValueError("oversize or incomplete record")
        t=row.rstrip("\r\n").split("\t")
        if t[:2]==["M2SCENE1","BEGIN"] and len(t)==9:
            if frame is not None:
                raise ValueError("nested frame")
            values=tuple(map(int,t[2:]))
            if values[0]<0 or values[3]>values[5] or values[4]>values[6]:
                raise ValueError("invalid frame")
            frame=values
            polygons=[]
        elif t[0]=="P" and len(t)==17 and frame is not None and pending is None:
            v=tuple(map(int,t[1:]))
            idx,bucket,window,n,luma,lod=v[:6]
            if idx!=len(polygons) or idx>=32768 or not 3<=n<=8 or not 0<=bucket<=65535 or not 0<=window<=255 or not 0<=luma<=255:
                raise ValueError("invalid polygon")
            if any(not 0<=a<=65535 for a in v[6:10]):
                raise ValueError("invalid texture header")
            if polygons and (window>polygons[-1].window or (window==polygons[-1].window and bucket<polygons[-1].bucket)):
                raise ValueError("board traversal order changed")
            pending=v
            verts=[]
        elif t[0]=="V" and len(t)==8 and pending is not None:
            if int(t[1])!=pending[0] or int(t[2])!=len(verts):
                raise ValueError("vertex sequence")
            v=tuple(map(float,t[3:]))
            if not all(math.isfinite(x) for x in v):
                raise ValueError("nonfinite vertex")
            verts.append(v)
            if len(verts)==pending[3]:
                p=pending
                polygons.append(Polygon(p[1],p[2],p[4],p[5],p[6:10],p[10:14],p[14:16],tuple(verts)))
                pending=None
        elif t[:2]==["M2SCENE1","END"] and len(t)==3 and frame is not None and pending is None:
            if not polygons or int(t[2])!=len(polygons):
                raise ValueError("frame count")
            yield Frame(frame[0],frame[1:3],frame[3:7],tuple(polygons))
            frame=None
        else:
            raise ValueError("invalid scene record")
    if frame is not None:
        raise ValueError("truncated scene frame")

def original_screen(frame,poly,vertex):
    # MAME documented pre-projection X/Y already include geometry focus.
    x,y,z,_,_=vertex
    if z<=0 or not math.isfinite(z):
        raise ValueError("depth outside diagnostic projection domain")
    return (frame.crtc[0]+poly.center[0]+x/z,
            384-poly.center[1]+frame.crtc[1]-y/z)
