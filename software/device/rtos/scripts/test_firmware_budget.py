import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from firmware_budget import ASSETS, BASE, RAM, APP_PERCENT, STATIC_RAM_LIMIT, enforce, measure
from target_manifest import OTA_BYTES


def summary(program=3867682, ram=215752):
    return (f"Sketch uses {program} bytes (92%) of program storage space. Maximum is 4194304 bytes.\n"
            f"Global variables use {ram} bytes (65%) of dynamic memory, leaving {RAM-ram} bytes "
            "for local variables. Maximum is 327680 bytes.\n")


class BudgetTest(unittest.TestCase):
    def test_pr14_baseline(self):
        rows = measure(summary(), 3867824, 6555899, OTA_BYTES)
        self.assertEqual(rows["image"]["remaining"], 326480)
        self.assertEqual(rows["static_ram"]["remaining"], 111928)
        self.assertTrue(all(row["delta"] == 0 for row in rows.values()))
        self.assertFalse(rows["program"]["passed"])
        self.assertFalse(rows["image"]["passed"])
        self.assertFalse(rows["static_ram"]["passed"])

    def test_limits_are_independent(self):
        for key in BASE:
            for extra in (0, 1):
                sizes = BASE.copy()
                for metric in ("program", "image"): sizes[metric] = OTA_BYTES * APP_PERCENT // 100
                sizes["static_ram"] = STATIC_RAM_LIMIT
                sizes[key] = (ASSETS if key == "assets" else OTA_BYTES * APP_PERCENT // 100 if key in ("program", "image") else STATIC_RAM_LIMIT) + extra
                log = summary(sizes["program"], sizes["static_ram"])
                rows = measure(log, sizes["image"], sizes["assets"], OTA_BYTES)
                self.assertEqual([k for k, v in rows.items() if not v["passed"]],
                                 [key] if extra else [])

    def test_reject_missing_ambiguous_or_inconsistent_log(self):
        for log in ("", summary()*2, summary().replace("111928", "0"),
                    summary().replace("4194304", "8388608"), summary(0)):
            with self.assertRaises(ValueError):
                measure(log, 3867824, 6555899, OTA_BYTES)

    def test_failure_keeps_summary(self):
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp)
            (run / "compile.log").write_text(summary())
            report = run / "summary.md"
            with patch.dict(os.environ, GITHUB_STEP_SUMMARY=str(report)):
                with self.assertRaisesRegex(ValueError, "image"):
                    enforce(run, 4000000, 6555899, OTA_BYTES)
            self.assertIn("|FAIL|", report.read_text())


if __name__ == "__main__":
    unittest.main()
