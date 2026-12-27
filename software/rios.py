"""RiOS local gateway. Run from the checkout with python rios.py --help."""
from gateway.agent_v2.__main__ import main

if __name__ == "__main__":
    import sys
    from pathlib import Path
    if sys.argv[1:] == ["--version"]:
        print("RiOS Watch", Path(__file__).with_name("VERSION").read_text().strip())
        raise SystemExit(0)
    try:
        main(default_engine="pi")
    except KeyboardInterrupt:
        pass
