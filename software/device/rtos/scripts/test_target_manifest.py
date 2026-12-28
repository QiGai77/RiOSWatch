#!/usr/bin/env python3
"""Target identity / platform-independent staging regression for Waveshare 1.43C."""
import json
from pathlib import Path, PureWindowsPath
import tempfile
import unittest
import target_manifest as target


class TargetTests(unittest.TestCase):
    def test_windows_path(self):
        root = PureWindowsPath(r"C:\repo\software")
        path = root / "device/rtos/firmware/rio_ws143c_display.cpp"
        self.assertEqual(target.relative_key(path, root), "device/rtos/firmware/rio_ws143c_display.cpp")

    def test_board_identity_and_tamper(self):
        source_root = Path(__file__).resolve().parents[3]
        self.assertEqual(target.verify_board(source_root)["board_id"], "waveshare-esp32s3-touch-amoled-143c")

        with tempfile.TemporaryDirectory() as out:
            root = Path(out) / "software"
            profile_file = root / target.PROFILE
            profile_file.parent.mkdir(parents=True)
            header_rel = Path("device/rtos/firmware/rio_board_ws143c_map.h")
            actual_header = root / header_rel
            actual_header.parent.mkdir(parents=True, exist_ok=True)
            actual_header.write_bytes((source_root / header_rel).read_bytes())

            original = json.loads((source_root / target.PROFILE).read_text(encoding="utf-8"))
            target.write_json(profile_file, original)
            self.assertTrue(target.verify_board(root)["flashable"])

            tampered = json.loads((source_root / target.PROFILE).read_text(encoding="utf-8"))
            tampered["pin_contract"]["soc"]["lcd_cs"]["gpio"] = 99
            target.write_json(profile_file, tampered)
            with self.assertRaisesRegex(ValueError, "pin contract mismatch"):
                target.verify_board(root)

            tampered = json.loads((source_root / target.PROFILE).read_text(encoding="utf-8"))
            tampered["wakeup"]["rtc_ext1_candidates"] = [38]
            target.write_json(profile_file, tampered)
            with self.assertRaisesRegex(ValueError, "Invalid ESP32-S3 RTC wake candidate"):
                target.verify_board(root)

    def test_current_partition_layout(self):
        root = Path(__file__).resolve().parents[3]
        target.check_partitions(root)
        lines = (root / f"{target.SKETCH_DIR}/partitions.csv").read_text().splitlines()
        entries = [line.split(",") for line in lines if line.strip() and not line.startswith("#")]
        apps = [entry for entry in entries if entry[1] == "app"]
        self.assertEqual([entry[2] for entry in apps], ["ota_0", "ota_1"])
        self.assertTrue(all(int(entry[4], 0) == target.OTA_BYTES for entry in apps))
        self.assertEqual(max(int(entry[3], 0) + int(entry[4], 0) for entry in entries), 8 * 1024 * 1024)


if __name__ == "__main__":
    unittest.main()
