"""RiOS local gateway. Run from the checkout with python rios.py --help."""
from __future__ import annotations

import sys
from pathlib import Path

from gateway.agent_v2.__main__ import main


def read_version() -> str:
    version_path = Path(__file__).with_name("VERSION")
    try:
        return version_path.read_text(encoding="utf-8").strip() or "unknown"
    except OSError:
        return "unknown"


def cli(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    if args in (["demo"], ["doctor"], ["benchmark"]):
        from reliability import run
        return run(args[0], read_version())
    if args == ["--version"]:
        print("RiOS Watch", read_version())
        return 0
    try:
        main(default_engine="pi")
    except KeyboardInterrupt:
        return 0
    return 0


if __name__ == "__main__":
    raise SystemExit(cli())
