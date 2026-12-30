import json, tempfile, unittest
from pathlib import Path
from shutil import copytree
from target_manifest import verify_board, PROFILE, check_partitions, source_paths, native_app_sources
from provision_waveshare import validated
ROOT=Path(__file__).resolve().parents[3]
class Board(unittest.TestCase):
    def test_profile(self):
        self.assertEqual(verify_board(ROOT)["resolution"],[412,412])
        check_partitions(ROOT)
    def test_active_bsp(self):
        active={path.name for path in source_paths(ROOT)}
        self.assertIn("rio_waveshare_146.cpp",active)
        self.assertIn("waveshare_146.ino",active)
        for retired in ("rio_ppg.cpp","rio_r30_wire.cpp","rio_ppg_wire.cpp","rio_sensor_hub.cpp"):self.assertNotIn(retired,active)
    def test_native_manifest_exact_and_rejects_missing_duplicate(self):
        actual = native_app_sources(ROOT)
        self.assertIn(ROOT / "src/app/rio_app.cpp", actual)
        self.assertIn(ROOT / "src/app/remote/rio_app_remote.cpp", actual)
        self.assertIn(ROOT / "src/apps/rio_svg_live_refresh.cpp", actual)
        self.assertNotIn(ROOT / "src/platform/platform_host.cpp", actual)
        with tempfile.TemporaryDirectory() as d:
            base = Path(d)
            copytree(ROOT / "src", base / "src")
            manifest = base / "src/app-sources.txt"
            original = manifest.read_text()
            rows = [p.relative_to(ROOT).as_posix() for p in actual]
            manifest.write_text(original + rows[0] + "\n")
            with self.assertRaisesRegex(ValueError, "manifest mismatch"):
                native_app_sources(base)
            manifest.write_text(original.replace(rows[0] + "\n", ""))
            with self.assertRaisesRegex(ValueError, "manifest mismatch"):
                native_app_sources(base)
            manifest.write_text(original)
            (base / rows[0]).unlink()
            with self.assertRaisesRegex(ValueError, "manifest mismatch"):
                native_app_sources(base)
    def test_private_config(self):
        cert="-----BEGIN CERTIFICATE-----\nTEST\n-----END CERTIFICATE-----"
        self.assertEqual(validated("wifi","password","https://gateway.example:8443/","abc",cert)["origin"],"https://gateway.example:8443")
        for url in ("http://gateway.example","https://user:secret@gateway.example","https://gateway.example/path"):
            with self.assertRaises(ValueError):validated("wifi","password",url,"abc",cert)
        with self.assertRaises(ValueError):validated("wifi\n","password","https://gateway.example","abc",cert)
    def test_reject_changes(self):
        with tempfile.TemporaryDirectory() as d:
            base=Path(d)
            (base/PROFILE).parent.mkdir(parents=True)
            (base/"device/boards/waveshare_146/bsp").mkdir(parents=True)
            header="device/boards/waveshare_146/bsp/rio_waveshare_146_map.h"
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
