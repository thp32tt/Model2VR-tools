#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Experimental camera-space scene -> native GPU clip packet.
Only explicitly selected object-view geometry. No automatic game calibration,
no whole-scene stereo certification, no ROM/texture distribution.
"""
import argparse
import json
import math
import os
import struct
import tempfile
from dataclasses import dataclass
from pathlib import Path
from scene_trace import read_frames,MATERIAL_BYTES

MAGIC=b"M2EYE001"
MATERIAL_MAGIC=b"M2EYE002"
DEPTH_MAGIC=b"M2EYE003"
LAYER_MAGIC=b"M2EYE004"
LAYER_HEADER=struct.Struct("<iiII")
HEADER=struct.Struct("<8sQIII")
TRIANGLE=struct.Struct("<IHH4HIi30f")
DEPTH_TRIANGLE=struct.Struct("<IHH4HIi33f")
MAX_POLYGONS=32768
MAX_TRIANGLES=MAX_POLYGONS*6

def finite_vector(values,n):
    if not isinstance(values,(list,tuple)) or len(values)!=n:
        raise ValueError("vector length")
    if any(type(x) not in (int,float) or not math.isfinite(x) for x in values):
        raise ValueError("nonfinite or nonnumeric vector")
    return tuple(float(x) for x in values)

@dataclass(frozen=True)
class Eye:
    position: tuple
    orientation: tuple # OpenXR local-to-reference xyzw
    fov: tuple # tangent angles: left,right,down,up

    @classmethod
    def parse(cls,data):
        p=finite_vector(data["position_m"],3)
        q=finite_vector(data["orientation_xyzw"],4)
        f=finite_vector(data["fov_tangents"],4)
        norm=sum(x*x for x in q)
        if abs(norm-1)>1e-4:
            raise ValueError("non-unit eye orientation")
        q=tuple(x/math.sqrt(norm) for x in q)
        if not (f[0]<0<f[1] and f[2]<0<f[3]) or min(f[1]-f[0],f[3]-f[2])<1e-4 or max(map(abs,f))>100:
            raise ValueError("invalid asymmetric eye FOV")
        return cls(p,q,f)

@dataclass(frozen=True)
class Profile:
    window: int
    viewport: tuple
    center: tuple
    focus: tuple
    axes: tuple # source xyz to OpenXR XYZ, signed 1-based permutation
    units_per_m: float
    near_m: float
    far_m: float
    eyes: tuple

    @classmethod
    def parse(cls,data):
        def ints(name,n):
            a=data[name]
            if not isinstance(a,list) or len(a)!=n or any(type(x)!=int for x in a):
                raise ValueError("invalid "+name)
            return tuple(a)
        axes=ints("axes",3)
        if sorted(map(abs,axes))!=[1,2,3]:
            raise ValueError("axes must be signed permutation")
        focus=finite_vector(data["focus"],2)
        if min(map(abs,focus))<1e-6:
            raise ValueError("invalid focus")
        scale,n,f=finite_vector([data["units_per_m"],data["near_m"],data["far_m"]],3)
        if not (1e-6<=scale<=1e9 and .001<=n<f<=1e6 and f/n<=1e8):
            raise ValueError("invalid explicit metric calibration")
        window=data["window"]
        if type(window)!=int or not 0<=window<=255:
            raise ValueError("window")
        eyes=data["eyes"]
        if not isinstance(eyes,list) or len(eyes)!=2:
            raise ValueError("eye pair required")
        left,right=map(Eye.parse,eyes)
        # A supplied synthetic or measured two-eye pose, never guessed IPD.
        baseline=math.dist(left.position,right.position)
        if not .01<=baseline<=.12:
            raise ValueError("eye baseline outside supported range")
        return cls(window,ints("viewport",4),ints("center",2),focus,axes,scale,n,f,(left,right))

def cross(a,b):
    return (a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0])

def inverse_rotate(q,v):
    u=tuple(-x for x in q[:3])
    t=tuple(2*x for x in cross(u,v))
    c=cross(u,t)
    return tuple(v[i]+q[3]*t[i]+c[i] for i in range(3))

def camera_point(profile,poly,vertex):
    if poly.kind!=1 or poly.focus!=profile.focus:
        raise ValueError("selected view lacks exact object focus")
    # MAME has already applied the object's matrix and focal scale.
    # Undo focus only; reapplying its object matrix would transform twice.
    xyz=(vertex[0]/poly.focus[0],vertex[1]/poly.focus[1],vertex[2])
    return tuple(xyz[abs(a)-1]*(1 if a>0 else -1)/profile.units_per_m for a in profile.axes)

def project(eye,point,near,far):
    v=tuple(point[i]-eye.position[i] for i in range(3))
    x,y,z=inverse_rotate(eye.orientation,v)
    d=-z
    l,r,b,t=eye.fov
    # D3D clip range z=0..w, OpenXR view forward=-Z. Keep homogeneous
    # coordinates (even behind near plane) for GPU clipping, not a 2D shift.
    out=((2*x-(r+l)*d)/(r-l),(2*y-(t+b)*d)/(t-b),far/(far-near)*(d-near),d)
    if not all(math.isfinite(a) and abs(a)<=1e12 for a in out):
        raise ValueError("invalid clip result")
    return out

def build_packet(frame,profile):
    total=len(frame.polygons)
    if not 0<total<=MAX_POLYGONS or not 0<=frame.number<2**64:
        raise ValueError("invalid frame")
    output=bytearray()
    selected=0
    triangles=0
    for index,p in enumerate(frame.polygons):
        if (p.window,p.viewport,p.center)!=(profile.window,profile.viewport,profile.center):
            continue # unclassified; not asserted HUD or included in eye packet
        if p.kind!=1 or p.focus!=profile.focus:
            raise ValueError("mixed or unattributed selected view")
        # Preserve the original convex clipped polygon's fan order.
        # This preview cannot recover polygons culled by the arcade camera.
        n=len(p.vertices)
        if not 3<=n<=8:
            raise ValueError("invalid polygon corners")
        v=[]
        for vertex in p.vertices:
            point=camera_point(profile,p,vertex)
            l=project(profile.eyes[0],point,profile.near_m,profile.far_m)
            r=project(profile.eyes[1],point,profile.near_m,profile.far_m)
            uv=tuple(vertex[3:])
            if len(uv)!=2 or not all(math.isfinite(x) and abs(x)<=1e12 for x in uv):
                raise ValueError("invalid UV")
            if frame.material:
                source_z=vertex[2]
                if not math.isfinite(source_z) or abs(source_z)>1e12:
                    raise ValueError("invalid original depth")
                v.append(l+r+uv+(source_z,))
            else:
                v.append(l+r+uv)
        for j in range(1,n-1):
            layout=DEPTH_TRIANGLE if frame.material else TRIANGLE
            output.extend(layout.pack(index,p.bucket,p.window,*p.texture,p.luma,p.lod,
                *(v[0]+v[j]+v[j+1])))
            triangles+=1
        selected+=1
    if not selected or triangles>MAX_TRIANGLES:
        raise ValueError("no selected world geometry or excessive triangle count")
    if frame.material and len(frame.material)!=MATERIAL_BYTES:
        raise ValueError("invalid frame material")
    magic=DEPTH_MAGIC if frame.material else MAGIC
    layers=b''
    if frame.background or frame.foreground:
        left,top,right,bottom=frame.clip
        w,h=right-left+1,bottom-top+1
        if not frame.material or not (0<=left<=511 and 0<=top<=511 and 1<=w<=512-left and 1<=h<=512-top):
            raise ValueError("invalid layer clip")
        if len(frame.background)!=w*h*4 or len(frame.foreground)!=w*h*4:
            raise ValueError("incomplete layers")
        if any(a!=255 for a in frame.background[3::4]) or any(a not in (0,255) for a in frame.foreground[3::4]):
            raise ValueError("invalid layer alpha")
        magic=LAYER_MAGIC
        layers=LAYER_HEADER.pack(left,top,w,h)+frame.background+frame.foreground
    return HEADER.pack(magic,frame.number,total,selected,triangles)+output+frame.material+layers

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("trace",type=Path)
    ap.add_argument("profile",type=Path)
    ap.add_argument("output",type=Path)
    ap.add_argument("--frame",required=True,type=int)
    a=ap.parse_args()
    profile=Profile.parse(json.loads(a.profile.read_text()))
    chosen=None
    with a.trace.open() as source:
        for frame in read_frames(source):
            if frame.number==a.frame:
                if chosen is not None:
                    raise ValueError("ambiguous repeated frame; use a fresh capture file")
                chosen=frame
    if chosen is None:
        raise ValueError("frame not found")
    packet=build_packet(chosen,profile)
    with tempfile.NamedTemporaryFile(dir=a.output.parent,delete=False) as out:
        tmp=Path(out.name)
        try:
            out.write(packet)
            out.flush()
            os.fsync(out.fileno())
            out.close()
            os.replace(tmp,a.output)
        finally:
            tmp.unlink(missing_ok=True)
    _,number,total,selected,triangles=HEADER.unpack_from(packet)
    print(f"Diagnostic geometry only: frame={number} selected={selected}/{total} triangles={triangles}")
if __name__=="__main__":
    main()
