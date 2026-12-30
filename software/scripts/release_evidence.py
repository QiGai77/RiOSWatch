"""Create a small review bundle from successful host acceptance reports."""
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def bundle(tasks, frames, output):
    version = (ROOT / "VERSION").read_text().strip()
    data = {"tasks50.json": tasks.read_bytes(), "frames.json": frames.read_bytes()}
    report = json.loads(data["tasks50.json"])
    names = (ROOT / "benchmarks/tasks50.txt").read_text().splitlines()
    rows = report["tasks"]
    if (report["version"] != version or report["passed"] is not True or
            len(set(names)) != 50 or [row["task"] for row in rows] != names or
            any(row["status"] != "passed" for row in rows)):
        raise ValueError("incomplete or mismatched acceptance report")
    images = json.loads(data["frames.json"])
    if (len(images) != 27 or not {"00-home.png", "level-stale.png", "battery-invalid.png"} <= images.keys()
            or not all(re.fullmatch("[0-9a-f]{64}", value) for value in images.values())):
        raise ValueError("invalid panel evidence")
    commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
    data["build.json"] = json.dumps(dict(version=version, checkout=commit,
                                        scope="host fixtures only"), indent=2).encode()
    data["SHA256SUMS"] = "".join(f"{hashlib.sha256(raw).hexdigest()}  {name}\n"
                                 for name, raw in data.items()).encode()
    with zipfile.ZipFile(output, "x", zipfile.ZIP_DEFLATED) as archive:
        for name, raw in data.items():
            archive.writestr(name, raw)
    print(data["SHA256SUMS"].decode())


if __name__ == "__main__":
    bundle(*map(Path, sys.argv[1:]))
