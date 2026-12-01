import csv
import tempfile
import unittest
from pathlib import Path
from tools.model2_shader_inventory import audit

class ShaderInventoryTest(unittest.TestCase):
    def run_rows(self, rows):
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder)/"capture.csv"
            with p.open("w",newline="") as f:
                w=csv.writer(f)
                w.writerow(["seq","event","a0","a1","a2","a3"])
                for i,row in enumerate(rows):
                    w.writerow([i,"model2_d3d9_private_shader_"+row[0],*row[1:]])
            return audit(p)

    def test_valid_and_truncated(self):
        rows=[("inventory_ready",1,1,0,0),
              ("created",1,32,(1<<32)|0xfffe0200,20),
              ("created_digest_lo",1,1,2,1),
              ("created_digest_hi",1,3,4,0),
              ("created_opcode",1,1,1,0),
              ("created_complete",1,1,1,1)]
        result=self.run_rows(rows)
        self.assertTrue(result["capture_integrity_ok"])
        self.assertEqual(result["unique_shader_count"],1)
        self.assertFalse(result["scene_usage_proven"])
        self.assertFalse(self.run_rows(rows[:-1])["capture_integrity_ok"])
        self.assertFalse(self.run_rows(rows+[("inventory_truncated",0,0,0,0)])["capture_integrity_ok"])
        with self.assertRaises(ValueError):
            self.run_rows(rows[:-1]+[("created_complete",1,2,1,1)])
