#!/usr/bin/env python3
"""Stage and fingerprint the actual compile-only MCU inputs; never flash."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

LVGL_PIN = "c016f72d4c125098287be5e83c0f1abed4706ee5"
OTA_BYTES = 4 * 1024 * 1024
CORE_VERSION = "3.3.11"
FQBN = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio,PartitionScheme=custom,USBMode=hwcdc,CDCOnBoot=cdc"
PROFILE = "device/boards/rios_r31/profile.json"


def relative_key(path, root):
    return path.relative_to(root).as_posix()


def _sexpr_span(text, start):
    depth, quote, escape = 0, False, False
    for i in range(start, len(text)):
        c = text[i]
        if quote:
            if escape:
                escape = False
            elif c == "\\":
                escape = True
            elif c == '"':
                quote = False
        elif c == '"':
            quote = True
        elif c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return text[start:i + 1]
    raise ValueError("Unbalanced KiCad expression")


def _pcb_footprint(text, ref):
    for footprint in re.finditer(r'\(footprint\s+"', text):
        block = _sexpr_span(text, footprint.start())
        if not re.search(r'\(property\s+"Reference"\s+"' + re.escape(ref) + r'"', block):
            continue
        return block
    raise ValueError(f"Missing {ref} footprint")


def _pcb_pads(text, ref):
    block = _pcb_footprint(text, ref)
    result = {}
    for pad in re.finditer(r'\(pad\s+"([^"]*)"', block):
        net = re.search(r'\(net\s+(?:\d+\s+)?"([^"]+)"\)', _sexpr_span(block, pad.start()))
        if net and pad.group(1):
            previous = result.setdefault(pad.group(1), net.group(1))
            if previous != net.group(1):
                raise ValueError(f"Conflicting duplicate {ref}.{pad.group(1)}")
    return result


def verify_pin_contract(root, profile):
    contract = profile["pin_contract"]
    header = (root / "device/rtos/firmware/rio_board_r33_map.h").read_text(encoding="utf-8-sig")
    constants = {k: int(v, 0) for k, v in re.findall(r'\b([a-z][a-z0-9_]*)\s*=\s*(0x[0-9a-f]+|[0-9]+)\b', header)}
    board = (root.parent / "hardware/kicad/mainboard/RiOS-Watch-R01.kicad_pcb").read_text(encoding="utf-8")
    u1 = _pcb_pads(board, "U1")
    # ESP32-S3-WROOM-1U module pad table, not the SoC QFN pad numbers.
    pad_gpio = dict(zip((4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,39),
                        (4,5,6,7,15,16,17,18,8,19,20,3,46,9,10,11,12,13,14,21,47,48,45,0,35,36,37,38,39,40,41,42,44,43,2,1)))
    soc = contract["soc"]
    if len(soc)!=29 or len({v["gpio"] for v in soc.values()})!=29:
        raise ValueError("Missing/duplicate R33 GPIO assignment")
    for name, pin in soc.items():
        if constants.get(name)!=pin["gpio"] or pad_gpio.get(int(pin["pad"]))!=pin["gpio"] or u1.get(pin["pad"])!=pin["net"]:
            raise ValueError(f"R33 solder/firmware pin mismatch: {name}")
    used = {v["pad"] for v in soc.values()}
    live_nets = {p for p,n in u1.items() if n.startswith("/") and n not in {"/GND","/3V3","/CHIP_EN"}}
    if live_nets!=used:
        raise ValueError("R33 unaccounted physical GPIO net")
    for ref, expected in contract["interfaces"].items():
        actual = _pcb_pads(board, ref)
        actual = {p:n for p,n in actual.items() if not n.startswith("unconnected-")}
        if actual != expected:
            raise ValueError(f"R33 interface mismatch: {ref}")
    for rel, expected_refs in contract["daughter_interfaces"].items():
        daughter = (root.parent / rel).read_text(encoding="utf-8")
        for ref, expected in expected_refs.items():
            actual = {p:n for p,n in _pcb_pads(daughter, ref).items() if not n.startswith("unconnected-")}
            if actual != expected:
                raise ValueError(f"R33 daughter interface mismatch: {rel} {ref}")
    # Fingerprints can be refreshed. Keep the unpopulated links explicit as well.
    hw = root.parent / "hardware"
    schematic = (hw / "kicad/mainboard/RiOS-Watch-R01.kicad_sch").read_text(encoding="utf-8")
    with (hw / "bom/mainboard.csv").open(encoding="utf-8-sig", newline="") as stream:
        parts = list(csv.DictReader(stream))
    placed = {ref for row in parts for ref in row["当前实装位号"].split()}
    omitted = {ref for row in parts for ref in row["当前DNP位号"].split()}
    symbols = {}
    for match in re.finditer(r'\(symbol\s+\(lib_id\s+', schematic):
        block = _sexpr_span(schematic, match.start())
        ref = re.search(r'\(property\s+"Reference"\s+"([^"]+)"', block)
        if ref:
            symbols[ref.group(1)] = block
    for ref in ("R7", "R10", "R29", "R30", "R32", "R48", "R49", "R50", "R51"):
        attr = re.search(r'\(attr\s+([^)]*)\)', _pcb_footprint(board, ref))
        if (not attr or "dnp" not in attr.group(1).split() or
                not re.search(r'\(dnp\s+yes\)', symbols.get(ref, "")) or
                ref in placed or ref not in omitted):
            raise ValueError(f"R33 {ref} must remain DNP in PCB, schematic and BOM")
    # G02's isolated RF path is a deliberate hardware safety gate.
    gnss = (root.parent / "hardware/kicad/gnss/RiOS-GNSS.kicad_pcb").read_text(encoding="utf-8")
    c3 = _pcb_footprint(gnss, "C3")
    attr = re.search(r'\(attr\s+([^)]*)\)', c3)
    if (not attr or "dnp" not in attr.group(1).split() or
            _pcb_pads(gnss, "C3") != {"1":"/RF_IN", "2":"/RF_ANT"}):
        raise ValueError("G02 isolated RF C3 must be DNP with distinct input and antenna nets")
    for group in ("i2c_addresses","expander"):
        if any(constants.get(k)!=v for k,v in contract[group].items()):
            raise ValueError(f"R33 {group} mismatch")
    if constants.get("gnss_uart")!=contract["gnss_uart"] or constants.get("gnss_baud")!=contract["gnss_baud"]:
        raise ValueError("R33 GNSS UART mismatch")

def verify_board(root):
    profile = json.loads((root / PROFILE).read_text(encoding="utf-8"))
    if profile["release"] != "REVIEW-HOLD" or profile["flashable"] is not False:
        raise ValueError("Board is on electrical/mechanical REVIEW-HOLD.")
    for rel, expected in profile["git_blobs"].items():
        p = Path(rel)
        if p.is_absolute() or ".." in p.parts or p.parts[:1] != ("hardware",):
            raise ValueError(f"Invalid board artifact path: {rel}")
        data = (root.parent / p).read_bytes()
        # Git text checkout may use CRLF on Windows; preserve binary archives.
        def blob_hash(value):
            return hashlib.sha1(f"blob {len(value)}\0".encode() + value).hexdigest()
        actual = blob_hash(data)
        if actual != expected and p.suffix != ".zip":
            actual = blob_hash(data.replace(b"\r\n", b"\n"))
        if actual != expected:
            raise ValueError(f"Board artifact differs from reviewed identity: {rel}")
    w = profile["wakeup"]
    pins = w["gpio_map"]
    candidates = set(w["rtc_ext1_candidates"])
    if any(pin < 0 or pin > 21 or pin in {0, 3, 19, 20} for pin in candidates):
        raise ValueError("Invalid ESP32-S3 EXT1 candidate")
    expected = {"crown_a": 38, "crown_b": 5, "crown_push": 4, "plus": 39,
                "minus": 40, "imu_int": 18, "touch_int": 1}
    if (pins != expected or candidates != {4} or
            set(w["not_rtc_wake"]) != {38, 39, 40} or
            set(w["light_digital_candidates"]) != {4, 39, 40} or
            set(w["rotary_static_phase_excluded"]) != {5, 38} or
            set(w["isolated"]) != {1, 2}):
        raise ValueError("Incorrect R33 paired-harness wake capability")
    if set(w["qualified_wake_sources"]):
        raise ValueError("No R33 wake source is physically qualified")
    verify_pin_contract(root, profile)
    return profile



def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for part in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(part)
    return digest.hexdigest()


def source_paths(root):
    for name in ("device/rtos/build-rtos.sh", "scripts/build_esp32s3.ps1", PROFILE,
                 "device/rtos/scripts/target_manifest.py",
                 "device/rtos/compile_only/esp32_rtos_compile_only.ino",
                 "device/rtos/compile_only/partitions.csv", "device/rio_device_port.cpp",
                 "lv_conf.h"):
        yield root / name
    for folder, suffixes in (
        ("src", {".cpp", ".c", ".h"}),
        ("include", {".h"}),
        ("device/rtos/firmware", {".cpp", ".c", ".h"}),
        ("assets", {".h", ".inc", ".c", ".cpp"}),
    ):
        yield from sorted(p for p in (root / folder).iterdir()
                          if p.is_file() and p.suffix in suffixes
                          and p.name not in {"platform_host.cpp", "rio_host.h"})


def fingerprint(root, paths):
    return {relative_key(p, root): sha(p) for p in sorted(set(paths))}


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8")


def staged_paths(run):
    return (p for folder in ("esp32_rtos_compile_only", "libraries")
            for p in (run / folder).rglob("*") if p.is_file())


def check_partitions(root):
    path = root / "device/rtos/compile_only/partitions.csv"
    entries = [line.split(",") for line in path.read_text().splitlines()
               if line.strip() and not line.startswith("#")]
    apps = [entry for entry in entries if entry[1] == "app"]
    if [(entry[2], int(entry[4], 0)) for entry in apps] != [
            ("ota_0", OTA_BYTES), ("ota_1", OTA_BYTES)]:
        raise ValueError("Expected exactly two 4 MiB OTA partitions.")
    bounds = sorted((int(entry[3], 0), int(entry[3], 0) + int(entry[4], 0)) for entry in entries)
    if bounds[-1][1] != 16 * 1024 * 1024 or any(start >= end for start, end in bounds) or any(
            end > next_start for (_, end), (next_start, _) in zip(bounds, bounds[1:])):
        raise ValueError("Invalid or overlapping 16 MiB target partitions.")
    if [int(entry[3], 0) for entry in apps] != [0x10000, 0x410000]:
        raise ValueError("Unexpected OTA app locations.")


def stage(root, run, lvgl):
    verify_lvgl(lvgl)
    check_partitions(root)
    manifest = fingerprint(root, source_paths(root))
    sketch = run / "esp32_rtos_compile_only"
    app = sketch / "src/app"
    assets = sketch / "src/assets"
    lib = run / "libraries/lvgl"
    for directory in (app, assets, lib):
        directory.mkdir(parents=True, exist_ok=False)
    for rel in manifest:
        source = root / rel
        if rel.startswith("device/rtos/compile_only/"):
            target = sketch / source.name
        elif rel == "lv_conf.h":
            continue
        elif source.parent.name == "assets":
            target = assets / source.name
        elif rel.startswith(("src/", "include/", "device/rtos/firmware/")) or rel == "device/rio_device_port.cpp":
            target = app / source.name
        else:
            continue
        if target.exists():
            raise ValueError(f"Duplicate staged source: {target.name}")
        shutil.copyfile(source, target)
    shutil.copyfile(root / "assets/rio_font_cjk.h", app / "rio_font_cjk.h")
    shutil.copyfile(assets / "rio_seed_pixels.inc", assets / "rio_seed_pixels.h")
    home = app / "rio_home.cpp"
    home.write_bytes(home.read_bytes().replace(b"../assets/rio_seed_pixels.inc", b"../assets/rio_seed_pixels.h"))
    shutil.copytree(lvgl / "src", lib / "src")
    for name in ("library.properties", "lvgl.h", "lvgl_private.h", "lv_version.h", "LICENCE.txt"):
        shutil.copyfile(lvgl / name, lib / name)
    shutil.copyfile(root / "lv_conf.h", lib / "src/lv_conf.h")
    if manifest != fingerprint(root, source_paths(root)):
        raise ValueError("Source changed while staging; repeat the build.")
    write_json(run / "target-source-hashes.json", manifest)
    write_json(run / "staged-source-hashes.json", fingerprint(run, staged_paths(run)))


def certify(root, run, fqbn, cli_version, core_version):
    if fqbn != FQBN or core_version != CORE_VERSION:
        raise ValueError("Incorrect target FQBN or ESP32 core version.")
    profile = verify_board(root)
    check_partitions(root)
    sources = json.loads((run / "target-source-hashes.json").read_text())
    staged = json.loads((run / "staged-source-hashes.json").read_text())
    if fingerprint(root, source_paths(root)) != sources:
        raise ValueError("Source changed during compile; no current-build certificate.")
    if fingerprint(run, staged_paths(run)) != staged:
        raise ValueError("Staged sources changed during compile; no certificate.")
    binary = run / "out/esp32_rtos_compile_only.ino.bin"
    elf = run / "out/esp32_rtos_compile_only.ino.elf"
    if not 0 < binary.stat().st_size <= OTA_BYTES or elf.stat().st_size <= 0:
        raise ValueError("Missing/invalid executable or image exceeds the 4 MiB OTA slot.")
    write_json(run / "target-build-evidence.json", {
        "scope": "compile-only; NOT flashed or hardware tested",
        "target_id": "esp32s3_rtos_compile_only", "flashable": False,
        "board_id": profile["board_id"], "board_release": profile["release"],
        "board_profile_sha256": sha(root / PROFILE),
        "lvgl_commit": LVGL_PIN, "arduino_cli": cli_version, "esp32_core": core_version,
        "fqbn": fqbn, "ota_slot_bytes": OTA_BYTES, "image_bytes": binary.stat().st_size,
        "source_manifest_sha256": sha(run / "target-source-hashes.json"),
        "staged_manifest_sha256": sha(run / "staged-source-hashes.json"),
        "artifacts": {p.name: sha(p) for p in (binary, elf)},
    })


def verify_lvgl(lvgl):
    git = ["git", "-C", str(lvgl)]
    if subprocess.check_output(git + ["rev-parse", "HEAD"], text=True).strip() != LVGL_PIN:
        raise ValueError("LVGL pinned clean checkout required")
    for args in (["diff", "--quiet"], ["diff", "--cached", "--quiet"]):
        subprocess.run(git + args, check=True)
    if subprocess.check_output(git + ["ls-files", "--others", "--exclude-standard", "--", "src"], text=True).strip():
        raise ValueError("LVGL checkout contains untracked sources")


def build(root, output, lvgl, cli, config, jobs):
    verify_board(root)
    command = [cli] + (["--config-file", config] if config else [])
    core_list = subprocess.check_output(command + ["core", "list"], text=True)
    versions = [line.split()[1] for line in core_list.splitlines() if line.split() and line.split()[0] == "esp32:esp32"]
    if versions != [CORE_VERSION]:
        raise ValueError(f"ESP32 Arduino core {CORE_VERSION} required; found {versions}")
    cli_version = subprocess.check_output(command + ["version"], text=True).strip()
    output.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix="run.", dir=output))
    stage(root, run, lvgl)
    command += ["compile", "--build-property", f"upload.maximum_size={OTA_BYTES}", "--jobs", str(jobs),
                "--libraries", str(run / "libraries"), "--fqbn", FQBN,
                "--build-path", str(run / "out"), str(run / "esp32_rtos_compile_only")]
    with (run / "compile.log").open("w", encoding="utf-8") as log:
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              encoding="utf-8", errors="replace") as proc:
            for line in proc.stdout:
                print(line, end="", flush=True)
                log.write(line)
            if proc.wait():
                raise subprocess.CalledProcessError(proc.returncode, command)
    certify(root, run, FQBN, cli_version, CORE_VERSION)
    print(f"Compile-only result (not flashable): {run / 'target-build-evidence.json'}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("stage", "certify", "build", "check-board"))
    parser.add_argument("root", type=Path)
    parser.add_argument("run", type=Path, nargs="?")
    parser.add_argument("--lvgl", type=Path)
    parser.add_argument("--fqbn")
    parser.add_argument("--cli-version")
    parser.add_argument("--core-version")
    parser.add_argument("--arduino-cli", default="arduino-cli")
    parser.add_argument("--arduino-config")
    parser.add_argument("--jobs", type=int, default=6)
    args = parser.parse_args()
    root = args.root.resolve()
    if args.action == "check-board":
        print(verify_board(root)["board_id"] + " REVIEW-HOLD; not flashable")
    elif args.action == "build":
        if not args.run or not 1 <= args.jobs <= 64:
            parser.error("build requires an output directory and 1..64 jobs")
        build(root, args.run.resolve(), (args.lvgl or root / "third_party/lvgl").resolve(),
              args.arduino_cli, args.arduino_config, args.jobs)
    elif args.action == "stage":
        if not args.run or not args.lvgl:
            parser.error("stage requires run and --lvgl")
        stage(root, args.run.resolve(), args.lvgl.resolve())
    else:
        if not args.run or not all((args.fqbn, args.cli_version, args.core_version)):
            parser.error("certify requires run and toolchain metadata")
        certify(root, args.run.resolve(), args.fqbn, args.cli_version, args.core_version)
