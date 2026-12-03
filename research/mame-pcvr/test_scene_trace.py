# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib,sys,unittest
from scene_trace import read_frames,original_screen,MATERIAL_BYTES
class SceneTests(unittest.TestCase):
    def test_cpp_fixture(self):
        with pathlib.Path(sys.argv[1]).open() as f:
            rows=f.readlines()
        frames=list(read_frames(rows))
        self.assertEqual(len(frames),1)
        frame=frames[0]
        self.assertEqual(frame.number,42)
        self.assertEqual([(p.window,p.bucket) for p in frame.polygons],[(1,2),(1,3),(0,0)])
        p=frame.polygons[0]
        self.assertEqual(p.texture,(0,1,2,3))
        self.assertEqual([p.kind for p in frame.polygons],[1,2,0])
        self.assertEqual(p.focus,(200.,180.))
        self.assertEqual(p.matrix[-3:],(4.,5.,6.))
        bad=rows.copy()
        bad[2]=bad[2].replace("G\t0\t1\t200","G\t0\t1\t0")
        with self.assertRaises(ValueError):
            list(read_frames(bad))
        with self.assertRaises(ValueError):
            list(read_frames(rows[:2]+rows[3:]))
        self.assertEqual(len(frame.material),MATERIAL_BYTES)
        self.assertEqual(frame.material[0x2000:0x2002],bytes([0x41,0x0c]))
        self.assertEqual(frame.material[98560:98564],bytes.fromhex("78563412"))
        self.assertEqual(frame.material[98560+0x100000:98564+0x100000],bytes.fromhex("01efcdab"))
        material_row=next(i for i,line in enumerate(rows) if line.startswith("M\t"))
        with self.assertRaises(ValueError):
            list(read_frames(rows[:material_row]+rows[material_row+1:]))
        self.assertEqual(len(frame.background),496*384*4)
        self.assertEqual(frame.background[:4],bytes.fromhex("112233ff"))
        self.assertEqual(frame.foreground[:4],bytes.fromhex("a1b2c3ff"))
        self.assertEqual(frame.foreground[100*4:101*4],bytes(4))
        b_row=next(i for i,line in enumerate(rows) if line.startswith("B\t"))
        f_row=next(i for i,line in enumerate(rows) if line.startswith("F\t"))
        for row in (b_row,f_row):
            with self.assertRaises(ValueError):
                list(read_frames(rows[:row]+rows[row+1:]))
        legacy=[line.replace("M2SCENE2","M2SCENE1") for line in rows if not line.startswith(("G\t","M\t","B\t","F\t"))]
        legacy[-1]="M2SCENE1\tEND\t3\n"
        self.assertEqual(list(read_frames(legacy))[0].polygons[0].kind,0)
        self.assertEqual(original_screen(frame,p,p.vertices[0]),(246,191))
        with self.assertRaises(ValueError):
            list(read_frames(rows[:-1]))
        bad=rows.copy()
        bad[1]=bad[1].replace("P\t0\t2\t1","P\t0\t2\t0")
        with self.assertRaises(ValueError):
            list(read_frames(bad))
if __name__=="__main__":
    unittest.main(argv=[sys.argv[0]])
