"""Compile-only resource limits for the pinned Waveshare toolchain."""
import os
import re
from pathlib import Path

# PR #14 run 52734575290, bytes. Growth is cumulative against this baseline.
BASE = {"program": 3867682, "image": 3867824, "static_ram": 215752, "assets": 6555899}
GROWTH = {"program": 8192, "image": 8192, "static_ram": 2048}
RAM = 327680
STATIC_RAM_LIMIT = 192 * 1024
APP_PERCENT = 70
ASSETS = 0x7C0000


def measure(log, image, assets, slot):
    def read(pattern):
        matches = re.findall(pattern, log, re.MULTILINE)
        if len(matches) != 1:
            raise ValueError("Expected one Arduino resource summary per metric")
        return tuple(map(int, matches[0]))

    program, flash_max = read(
        r"^Sketch uses (\d+) bytes .*?Maximum is (\d+) bytes\.\s*$")
    ram, free, ram_max = read(
        r"^Global variables use (\d+) bytes .*?leaving (\d+) bytes .*?Maximum is (\d+) bytes\.\s*$")
    if flash_max != slot or ram_max != RAM or ram + free != RAM:
        raise ValueError("Inconsistent Arduino target capacities")
    used = dict(program=program, image=image, static_ram=ram, assets=assets)
    capacities = dict(program=slot, image=slot, static_ram=RAM, assets=ASSETS)
    rows = {}
    for name, size in used.items():
        if size <= 0:
            raise ValueError(f"Invalid {name} size")
        capacity = capacities[name]
        limit = min(capacity, BASE[name] + GROWTH.get(name, capacity))
        if name in ("program", "image"):
            limit = min(limit, slot * APP_PERCENT // 100)
        elif name == "static_ram":
            limit = min(limit, STATIC_RAM_LIMIT)
        rows[name] = dict(used=size, capacity=capacity, remaining=capacity-size,
                          delta=size-BASE[name], limit=limit, passed=size <= limit)
    return rows


def enforce(run, image, assets, slot):
    rows = measure((run / "compile.log").read_text(encoding="utf-8"), image, assets, slot)
    lines = ["### Waveshare compile-only budget (bytes, vs 15dc080)",
             "|Metric|Used|Capacity|Remaining|Delta|Limit|Result|",
             "|---|---:|---:|---:|---:|---:|---|"]
    for name, row in rows.items():
        status = "PASS" if row["passed"] else "FAIL"
        lines.append(f"|{name}|{row['used']}|{row['capacity']}|{row['remaining']}|"
                     f"{row['delta']:+}|{row['limit']}|{status}|")
    report = "\n".join(lines) + "\n"
    print(report)
    if os.getenv("GITHUB_STEP_SUMMARY"):
        with Path(os.environ["GITHUB_STEP_SUMMARY"]).open("a", encoding="utf-8") as out:
            out.write(report)
    failed = [key for key, row in rows.items() if not row["passed"]]
    if failed:
        raise ValueError("Firmware budget exceeded: " + ", ".join(failed))
    return rows
