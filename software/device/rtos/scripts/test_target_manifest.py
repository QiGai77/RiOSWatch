#!/usr/bin/env python3
"""Target identity / platform-independent staging regression, no MCU emulation."""
import hashlib
import json
from pathlib import Path, PureWindowsPath
import tempfile
import unittest
import target_manifest as target


class TargetTests(unittest.TestCase):
    def test_windows_path(self):
        root = PureWindowsPath(r"C:\repo\software")
        path = root / "device/rtos/firmware/rio_board_bsp.cpp"
        self.assertEqual(target.relative_key(path, root), "device/rtos/firmware/rio_board_bsp.cpp")

    def test_board_identity_and_tamper(self):
        with tempfile.TemporaryDirectory() as out:
            base = Path(out)
            root = base / "software"
            profile_file = root / target.PROFILE
            profile_file.parent.mkdir(parents=True)
            hardware = base / "hardware/native.kicad_pcb"
            hardware.parent.mkdir()
            content = b"board\n"
            hardware.write_bytes(content.replace(b"\n", b"\r\n"))
            digest = hashlib.sha1(f"blob {len(content)}\0".encode() + content).hexdigest()
            source_root = Path(__file__).resolve().parents[3]
            original = json.loads((source_root / target.PROFILE).read_text(encoding="utf-8"))
            # Exercise the actual board/firmware pin contract, not a mock map.
            board_rel = Path("hardware/kicad/mainboard/RiOS-Watch-R01.kicad_pcb")
            actual_board = base / board_rel
            actual_board.parent.mkdir(parents=True)
            actual_board.write_bytes((source_root.parent / board_rel).read_bytes())
            for rel in ("hardware/kicad/mainboard/RiOS-Watch-R01.kicad_sch", "hardware/bom/mainboard.csv"):
                (base / rel).parent.mkdir(parents=True, exist_ok=True)
                (base / rel).write_bytes((source_root.parent / rel).read_bytes())
            for rel in original["pin_contract"]["daughter_interfaces"]:
                daughter = base / rel
                daughter.parent.mkdir(parents=True, exist_ok=True)
                daughter.write_bytes((source_root.parent / rel).read_bytes())
            header_rel = Path("device/rtos/firmware/rio_board_r33_map.h")
            actual_header = root / header_rel
            actual_header.parent.mkdir(parents=True, exist_ok=True)
            actual_header.write_bytes((source_root / header_rel).read_bytes())
            original["git_blobs"] = {"hardware/native.kicad_pcb": digest}
            target.write_json(profile_file, original)
            self.assertEqual(target.verify_board(root)["release"], "REVIEW-HOLD")
            bom = base / "hardware/bom/mainboard.csv"
            saved = bom.read_bytes()
            bom.write_bytes(saved.replace(b",,R7,", b",R7,,"))
            with self.assertRaisesRegex(ValueError, "R7 must remain DNP"):
                target.verify_board(root)
            bom.write_bytes(saved)
            hardware.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "differs"):
                target.verify_board(root)
            hardware.write_bytes(content)
            original["wakeup"]["gpio_map"]["crown_push"] = 38
            target.write_json(profile_file, original)
            with self.assertRaisesRegex(ValueError, "Incorrect R33"):
                target.verify_board(root)
            original["wakeup"]["gpio_map"]["crown_push"] = 4
            original["wakeup"]["qualified_wake_sources"] = [4]
            target.write_json(profile_file, original)
            with self.assertRaisesRegex(ValueError, "No R33 wake source"):
                target.verify_board(root)
            original["wakeup"]["qualified_wake_sources"] = []
            original["pin_contract"]["soc"]["lcd_cs"]["pad"] = "18"
            target.write_json(profile_file, original)
            with self.assertRaisesRegex(ValueError, "R33 solder/firmware pin mismatch"):
                target.verify_board(root)
            original["pin_contract"]["soc"]["lcd_cs"]["pad"] = "17"
            target.write_json(profile_file, original)
            gnss = base / "hardware/kicad/gnss/RiOS-GNSS.kicad_pcb"
            text = gnss.read_text(encoding="utf-8")
            c3 = target._pcb_footprint(text, "C3")
            self.assertIn("(attr smd dnp)", c3)
            gnss.write_text(text.replace(c3, c3.replace("(attr smd dnp)", "(attr smd)")), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "G02 isolated RF C3"):
                target.verify_board(root)
            gnss.write_text(text, encoding="utf-8")
            original["git_blobs"] = {"../forbidden.txt": digest}
            target.write_json(profile_file, original)
            with self.assertRaisesRegex(ValueError, "Invalid board"):
                target.verify_board(root)

    def test_current_partition_layout(self):
        root = Path(__file__).resolve().parents[3]
        target.check_partitions(root)
        lines = (root / "device/rtos/compile_only/partitions.csv").read_text().splitlines()
        entries = [line.split(",") for line in lines if line.strip() and not line.startswith("#")]
        apps = [entry for entry in entries if entry[1] == "app"]
        self.assertEqual([entry[2] for entry in apps], ["ota_0", "ota_1"])
        self.assertTrue(all(int(entry[4], 0) == target.OTA_BYTES for entry in apps))
        self.assertEqual(max(int(entry[3], 0) + int(entry[4], 0) for entry in entries), 16*1024*1024)


if __name__ == "__main__":
    unittest.main()
