# SPDX-License-Identifier: GPL-2.0-or-later
import dataclasses,json,math,sys,unittest
from pathlib import Path
from scene_trace import read_frames
from stereo_packet import *

def profile_data():
    return {"window":1,"viewport":[0,0,496,384],"center":[248,192],
        "focus":[200,180],"axes":[1,2,-3],"units_per_m":10,"near_m":.05,"far_m":100,
        "eyes":[{"position_m":[-.032,0,0],"orientation_xyzw":[0,0,0,1],
                 "fov_tangents":[-1.1,.9,-1,1]},
                {"position_m":[.032,0,0],"orientation_xyzw":[0,0,0,1],
                 "fov_tangents":[-.9,1.1,-1,1]}]}

class StereoTests(unittest.TestCase):
    def setUp(self):
        self.data=profile_data()
        self.profile=Profile.parse(self.data)
        with Path(sys.argv[1]).open() as f:
            self.frame=list(read_frames(f))[0]
        # The fixture also contains direct-data with the same view key:
        # this cannot be silently treated as a 3D object.
        self.object_only=dataclasses.replace(self.frame,polygons=(self.frame.polygons[0],self.frame.polygons[2]))
    def test_source_and_packet(self):
        with self.assertRaisesRegex(ValueError,"mixed"):
            build_packet(self.frame,self.profile)
        packet=build_packet(self.object_only,self.profile)
        self.assertEqual(HEADER.unpack_from(packet),(LAYER_MAGIC,42,2,1,1))
        values=DEPTH_TRIANGLE.unpack_from(packet,HEADER.size)
        self.assertEqual(values[:9],(0,2,1,0,1,2,3,128,1))
        self.assertNotEqual(values[9:13],values[13:17])
        self.assertEqual(values[17:19],(0.,0.))
        self.assertEqual(values[19],10.)
        pos=HEADER.size+DEPTH_TRIANGLE.size
        self.assertEqual(len(packet),pos+MATERIAL_BYTES+16+2*496*384*4)
        self.assertEqual(packet[pos:pos+MATERIAL_BYTES],self.frame.material)
        self.assertEqual(LAYER_HEADER.unpack_from(packet,pos+MATERIAL_BYTES),(0,0,496,384))
        self.assertEqual(packet[-len(self.frame.foreground):],self.frame.foreground)
        depth=build_packet(dataclasses.replace(self.object_only,background=b'',foreground=b''),self.profile)
        self.assertEqual(HEADER.unpack_from(depth)[0],DEPTH_MAGIC)
        legacy=build_packet(dataclasses.replace(self.object_only,material=b'',background=b'',foreground=b''),self.profile)
        self.assertEqual(HEADER.unpack_from(legacy)[0],MAGIC)
        self.assertEqual(camera_point(self.profile,self.object_only.polygons[0],
            self.object_only.polygons[0].vertices[0]),(-.01,10/180/10,-1.))
        Path(sys.argv[2]).write_bytes(packet)
    def test_projection(self):
        eye=Eye.parse({"position_m":[0,0,0],"orientation_xyzw":[0,0,0,1],
                       "fov_tangents":[-.5,1,-1,2]})
        for point,expected in [((-.5,-1,-1),(-1,-1)),((1,2,-1),(1,1))]:
            p=project(eye,point,.1,10)
            self.assertAlmostEqual(p[0]/p[3],expected[0])
            self.assertAlmostEqual(p[1]/p[3],expected[1])
        self.assertAlmostEqual(project(eye,(0,0,-.1),.1,10)[2],0)
        p=project(eye,(0,0,-10),.1,10)
        self.assertAlmostEqual(p[2],p[3])
        self.assertLess(project(eye,(0,0,.1),.1,10)[3],0)
        # +90deg yaw camera: original -X direction becomes view -Z.
        q=math.sqrt(.5)
        rotated=dataclasses.replace(eye,orientation=(0,q,0,q))
        self.assertAlmostEqual(inverse_rotate(rotated.orientation,(-1,0,0))[2],-1)
    def test_invalid(self):
        for key,value in [("axes",[1,1,-3]),("units_per_m",0),("focus",[0,180]),("far_m",.01)]:
            data=profile_data();data[key]=value
            with self.assertRaises(ValueError):Profile.parse(data)
        p=dataclasses.replace(self.object_only.polygons[0],focus=(201,180))
        with self.assertRaises(ValueError):
            build_packet(dataclasses.replace(self.object_only,polygons=(p,)),self.profile)
        p=dataclasses.replace(self.object_only.polygons[0],vertices=(
            (float("nan"),0,10,0,0),)+self.object_only.polygons[0].vertices[1:])
        with self.assertRaises(ValueError):
            build_packet(dataclasses.replace(self.object_only,polygons=(p,)),self.profile)
if __name__=="__main__":unittest.main(argv=[sys.argv[0]])
