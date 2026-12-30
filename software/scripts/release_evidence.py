"""Create a small review bundle from successful host acceptance reports."""
import hashlib
import json
import math
from pathlib import Path
import re
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from scripts.evidence_identity import snapshot
sys.path.insert(0,str(ROOT/"tests"))
from waveshare_all_pages import APPS, check_png


def bundle(tasks, frames, output):
    if not __debug__:raise RuntimeError("panel evidence checks require Python assertions enabled")
    version = (ROOT / "VERSION").read_text().strip()
    identity = snapshot()
    if identity["tracked_dirty"]:raise ValueError("tracked source changes or unexpected files: cannot attest a release revision: " + ", ".join(identity.get("dirty_paths",[])))
    data = {"tasks50.json": tasks.read_bytes(), "frames.json": frames.read_bytes(),
            "frames-meta.json": (frames.parent/"frames-meta.json").read_bytes()}
    report = json.loads(data["tasks50.json"])
    names = (ROOT / "benchmarks/tasks50.txt").read_text().splitlines()
    rows = report["tasks"]
    if (report["version"] != version or report["passed"] is not True or report.get("scope")!="local fixtures" or
            report.get("checkout")!=identity["checkout"] or report.get("tracked_dirty") is not False or
            len(set(names)) != 50 or [row["task"] for row in rows] != names or
            any(row["status"] != "passed" or not isinstance(row.get("seconds"),(int,float)) or
                isinstance(row["seconds"],bool) or not math.isfinite(row["seconds"]) or row["seconds"]<0 for row in rows)):
        raise ValueError("incomplete or mismatched acceptance report")
    images = json.loads(data["frames.json"])
    expected_frames={"00-home.png", "battery-fresh.png", "battery-invalid.png", "level-fresh.png", "level-stale.png"}
    expected_frames.update(f"{i:02d}-{name.lower()}.png" for i,(_,name,_) in enumerate(APPS,1))
    if (set(images) != expected_frames or
            not all(isinstance(value,str) and re.fullmatch("[0-9a-f]{64}", value) for value in images.values())):
        raise ValueError("invalid panel evidence")
    meta=json.loads(data["frames-meta.json"])
    if (meta.get("scope")!="native host panel" or meta.get("checkout")!=identity["checkout"] or
            meta.get("tracked_dirty") is not False or meta.get("frames_sha256")!=hashlib.sha256(data["frames.json"]).hexdigest()):
        raise ValueError("stale or mismatched panel provenance")
    candidates=[frames.parent.parent/name for name in ("rios_watch","rios_watch.exe")]
    binary=next((path for path in candidates if path.is_file()),None)
    if not binary or hashlib.sha256(binary.read_bytes()).hexdigest()!=meta.get("host_binary_sha256"):
        raise ValueError("missing or mismatched tested host binary")
    for name, expected in images.items():
        if check_png(frames.parent/name)!=expected:
            raise ValueError(f"panel capture integrity mismatch: {name}")
    if snapshot()!=identity:raise ValueError("source revision changed while bundling")
    data["build.json"] = json.dumps(dict(version=version, checkout=identity["checkout"],
                                        scope="host fixtures only"), indent=2).encode()
    data["SHA256SUMS"] = "".join(f"{hashlib.sha256(raw).hexdigest()}  {name}\n"
                                 for name, raw in data.items()).encode()
    with zipfile.ZipFile(output, "x", zipfile.ZIP_DEFLATED) as archive:
        for name, raw in data.items():
            archive.writestr(name, raw)
    print(data["SHA256SUMS"].decode())


if __name__ == "__main__":
    bundle(*map(Path, sys.argv[1:]))
