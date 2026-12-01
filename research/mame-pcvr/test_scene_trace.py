# SPDX-License-Identifier: GPL-2.0-or-later
import pathlib,sys,unittest
from scene_trace import read_frames,original_screen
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
        self.assertEqual(original_screen(frame,p,p.vertices[0]),(246,191))
        with self.assertRaises(ValueError):
            list(read_frames(rows[:-1]))
        bad=rows.copy()
        bad[1]=bad[1].replace("P\t0\t2\t1","P\t0\t2\t0")
        with self.assertRaises(ValueError):
            list(read_frames(bad))
if __name__=="__main__":
    unittest.main(argv=[sys.argv[0]])
