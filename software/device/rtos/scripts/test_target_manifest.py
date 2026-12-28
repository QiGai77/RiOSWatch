import json, tempfile, unittest
from pathlib import Path
from shutil import copytree
from target_manifest import verify_board, PROFILE, check_partitions
ROOT=Path(__file__).resolve().parents[3]
class Board(unittest.TestCase):
    def test_profile(self):
        self.assertEqual(verify_board(ROOT)["resolution"],[412,412])
        check_partitions(ROOT)
    def test_reject_changes(self):
        with tempfile.TemporaryDirectory() as d:
            base=Path(d)
            (base/PROFILE).parent.mkdir(parents=True)
            (base/"device/rtos/firmware").mkdir(parents=True)
            header="device/rtos/firmware/rio_waveshare_146_map.h"
            (base/header).write_bytes((ROOT/header).read_bytes())
            p=json.loads((ROOT/PROFILE).read_text())
            for mut in ("pin","capability","flashable"):
                candidate=json.loads(json.dumps(p))
                if mut=="pin":candidate["gpio"]["lcd_d0"]=45
                if mut=="capability":candidate["capabilities"]["gnss"]=True
                if mut=="flashable":candidate["flashable"]=True
                (base/PROFILE).write_text(json.dumps(candidate))
                with self.assertRaises(ValueError):verify_board(base)
if __name__=="__main__":unittest.main()
