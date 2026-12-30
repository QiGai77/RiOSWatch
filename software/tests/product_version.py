"""Ensure standalone components agree with VERSION."""
import json
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
version = (root / "VERSION").read_text().strip()
if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
    raise SystemExit("Invalid product version")
if json.loads((root / "simulator/web/package.json").read_text("utf8"))["version"] != version:
    raise SystemExit("Web package version mismatch")
for name, expected in {
    "include/rio_version.h": f'#define RIO_VERSION "{version}"',
    "companion/service.py": f'"RiOS-Companion/{version}"',
    "companion/connect/bridge.py": f'"RiOSConnect/{version}"',
    "simulator/web/public/index.html": f"<title>RiOS Watch {version} ",
    "simulator/web/public/applications.js": f'"RiOS Watch {version}"',
    "README.md": f'alt="Version {version}"',
    "README.en.md": f"RiOS Watch {version}</h1>",
}.items():
    if expected not in (root / name).read_text("utf8"):
        raise SystemExit(f"Product version mismatch in {name}")
# The Chinese README intentionally uses a centered, versionless wordmark
# and a version badge. Verify the visual badge too, rather than forcing a
# different heading layout or allowing two inconsistent versions.
if f"https://img.shields.io/badge/version-{version}-" not in (root / "README.md").read_text("utf8"):
    raise SystemExit("Product version mismatch in README.md badge")
for doc in ("../README.md", "../README.en.md"):
    doc_text = (root / doc).read_text("utf8")
    if f"https://img.shields.io/badge/version-{version}-" not in doc_text or f'alt="Version {version}"' not in doc_text:
        raise SystemExit(f"Product version mismatch in {doc} badge")
sys.path.insert(0, str(root))
from gateway.rio_gateway import Handler
if Handler.server_version != f"RiOSGateway/{version}":
    raise SystemExit("Gateway HTTP product version mismatch")
print("PASS RiOS Watch", version)
