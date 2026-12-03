#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read complete, bounded local diagnostic scene frames. No metric claim."""
import math
MATERIAL_BYTES=0x4000+0xc000+0x8000+256+2*0x100000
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
    kind: int=0
    focus: tuple=(0.,0.)
    matrix: tuple=(0.,)*12

@dataclass(frozen=True)
class Frame:
    number: int
    crtc: tuple
    clip: tuple
    polygons: tuple
    material: bytes=b''
    background: bytes=b''
    foreground: bytes=b''

def read_frames(lines):
    frame=None
    polygons=[]
    pending=None
    verts=[]
    version=None
    geometry=None
    material=bytearray()
    background=bytearray()
    foreground=bytearray()
    plane_size=0
    for row in lines:
        if len(row)>1024 or not row.endswith("\n"):
            raise ValueError("oversize or incomplete record")
        t=row.rstrip("\r\n").split("\t")
        if t[0] in ("M2SCENE1","M2SCENE2") and t[1:2]==["BEGIN"] and len(t)==9:
            version=t[0]
            if frame is not None:
                raise ValueError("nested frame")
            values=tuple(map(int,t[2:]))
            if values[0]<0 or values[3]>values[5] or values[4]>values[6]:
                raise ValueError("invalid frame")
            frame=values
            polygons=[]
            material=bytearray()
            background=bytearray()
            foreground=bytearray()
            width,height=values[5]-values[3]+1,values[6]-values[4]+1
            plane_size=width*height*4 if 1<=width<=512 and 1<=height<=512 else 0
        elif t[0]=="P" and len(t)==17 and frame is not None and pending is None and not material and not background and not foreground:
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
            geometry=(0,(0.,0.),(0.,)*12) if version=="M2SCENE1" else None
        elif t[0]=="G" and len(t)==17 and version=="M2SCENE2" and pending is not None and geometry is None:
            if int(t[1])!=pending[0]:
                raise ValueError("geometry sequence")
            kind=int(t[2])
            values=tuple(map(float,t[3:]))
            if kind not in (0,1,2) or not all(math.isfinite(x) for x in values):
                raise ValueError("invalid geometry source")
            if kind==1 and (values[0]==0 or values[1]==0):
                raise ValueError("invalid focus")
            if kind!=1 and any(values):
                raise ValueError("unattributed geometry metadata")
            geometry=(kind,values[:2],values[2:])
        elif t[0]=="V" and len(t)==8 and pending is not None and geometry is not None:
            if int(t[1])!=pending[0] or int(t[2])!=len(verts):
                raise ValueError("vertex sequence")
            v=tuple(map(float,t[3:]))
            if not all(math.isfinite(x) for x in v):
                raise ValueError("nonfinite vertex")
            verts.append(v)
            if len(verts)==pending[3]:
                p=pending
                polygons.append(Polygon(p[1],p[2],p[4],p[5],p[6:10],p[10:14],p[14:16],tuple(verts),*geometry))
                pending=None
        elif t[0]=="M" and len(t)==3 and version=="M2SCENE2" and frame is not None and pending is None and polygons and not background and not foreground:
            if int(t[1])!=len(material) or len(t[2])!=512 or len(material)>=MATERIAL_BYTES:
                raise ValueError("material sequence or size")
            data=bytes.fromhex(t[2])
            if len(data)!=256:
                raise ValueError("invalid material block")
            material.extend(data)
        elif t[0] in ("B","F") and len(t)==3 and version=="M2SCENE2" and frame is not None and pending is None and len(material)==MATERIAL_BYTES:
            dest=background if t[0]=="B" else foreground
            if not plane_size or (t[0]=="B" and foreground) or (t[0]=="F" and len(background)!=plane_size):
                raise ValueError("plane order")
            count=min(256,plane_size-len(dest))
            if count<=0 or int(t[1])!=len(dest) or len(t[2])!=count*2:
                raise ValueError("plane sequence")
            data=bytes.fromhex(t[2])
            if len(data)!=count or any(a not in ((255,) if t[0]=="B" else (0,255)) for a in data[3::4]):
                raise ValueError("plane alpha or data")
            dest.extend(data)
        elif t[:2]==[version,"END"] and len(t) in (3,4,5) and frame is not None and pending is None:
            if not polygons or int(t[2])!=len(polygons):
                raise ValueError("frame count")
            if material:
                if len(t)<4 or int(t[3])!=MATERIAL_BYTES or len(material)!=MATERIAL_BYTES:
                    raise ValueError("incomplete material snapshot")
            elif len(t)!=3:
                raise ValueError("missing material snapshot")
            if background or foreground:
                if len(t)!=5 or int(t[4])!=plane_size or len(background)!=plane_size or len(foreground)!=plane_size:
                    raise ValueError("incomplete plane pair")
            elif len(t)==5:
                raise ValueError("missing plane pair")
            yield Frame(frame[0],frame[1:3],frame[3:7],tuple(polygons),bytes(material),bytes(background),bytes(foreground))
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
