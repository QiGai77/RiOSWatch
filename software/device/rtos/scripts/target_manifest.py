#!/usr/bin/env python3
"""Stage and verify the Waveshare ESP32-S3-Touch-AMOLED-1.43C MCU target."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

LVGL_PIN = "c016f72d4c125098287be5e83c0f1abed4706ee5"
FLASH_BYTES = 8 * 1024 * 1024
OTA_BYTES = 0x380000  # 3.5 MiB per OTA slot (fits 8 MiB flash)
CORE_VERSION = "3.3.11"
FQBN = "esp32:esp32:esp32s3:FlashSize=8M,PSRAM=opi,FlashMode=qio,PartitionScheme=custom,USBMode=hwcdc,CDCOnBoot=cdc"
PROFILE = "device/boards/waveshare_amoled_143c/profile.json"
SKETCH_DIR = "device/rtos/waveshare_143c"
SKETCH_NAME = "waveshare_143c"


def relative_key(path, root):
    return path.relative_to(root).as_posix()


def verify_pin_contract(root, profile):
    contract = profile["pin_contract"]
    header = (root / "device/rtos/firmware/rio_board_ws143c_map.h").read_text(encoding="utf-8-sig")
    constants = {
        k: int(v, 0)
        for k, v in re.findall(r'\b([a-z][a-z0-9_]*)\s*=\s*(0x[0-9a-fA-F]+|[0-9]+)\b', header)
    }
    soc = contract["soc"]
    if len(soc) < 20 or len({v["gpio"] for v in soc.values()}) != len(soc):
        raise ValueError("Missing/duplicate Waveshare 1.43C GPIO assignment")
    for name, pin in soc.items():
        if constants.get(name) != pin["gpio"]:
            raise ValueError(f"Waveshare 1.43C pin contract mismatch: {name}")
    for key, val in contract["i2c_addresses"].items():
        if constants.get(key) != val:
            raise ValueError(f"Waveshare 1.43C I2C address mismatch: {key}")
    disp = contract["display"]
    if (constants.get("lcd_width") != disp["width"] or
            constants.get("lcd_height") != disp["height"] or
            constants.get("lcd_col_offset") != disp["col_offset"] or
            constants.get("lcd_te") != disp["te_gpio"]):
        raise ValueError("Waveshare 1.43C display contract mismatch")


def verify_board(root):
    profile = json.loads((root / PROFILE).read_text(encoding="utf-8"))
    if profile.get("board_id") != "waveshare-esp32s3-touch-amoled-143c":
        raise ValueError("Unexpected board_id in profile.json")
    if profile.get("flash_mib") != 8 or profile.get("psram_mib") != 8 or profile.get("flashable") is not True:
        raise ValueError("Waveshare 1.43C requires 8 MiB Flash, 8 MiB PSRAM, flashable=true")
    if profile.get("fqbn") != FQBN:
        raise ValueError("FQBN mismatch in profile.json")
    w = profile["wakeup"]
    candidates = set(w["rtc_ext1_candidates"])
    if not candidates or any(pin < 0 or pin > 21 or pin in {3, 19, 20} for pin in candidates):
        raise ValueError("Invalid ESP32-S3 RTC wake candidate")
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
                 f"{SKETCH_DIR}/{SKETCH_NAME}.ino",
                 f"{SKETCH_DIR}/partitions.csv", "device/rio_device_port.cpp",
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
    return (p for folder in (SKETCH_NAME, "libraries")
            for p in (run / folder).rglob("*") if p.is_file())


def check_partitions(root):
    path = root / f"{SKETCH_DIR}/partitions.csv"
    entries = [line.split(",") for line in path.read_text().splitlines()
               if line.strip() and not line.startswith("#")]
    apps = [entry for entry in entries if entry[1] == "app"]
    if [(entry[2], int(entry[4], 0)) for entry in apps] != [
            ("ota_0", OTA_BYTES), ("ota_1", OTA_BYTES)]:
        raise ValueError("Expected exactly two 3.5 MiB OTA partitions.")
    bounds = sorted((int(entry[3], 0), int(entry[3], 0) + int(entry[4], 0)) for entry in entries)
    if bounds[-1][1] != FLASH_BYTES or any(start >= end for start, end in bounds) or any(
            end > next_start for (_, end), (next_start, _) in zip(bounds, bounds[1:])):
        raise ValueError("Invalid or overlapping 8 MiB target partitions.")
    if [int(entry[3], 0) for entry in apps] != [0x10000, 0x390000]:
        raise ValueError("Unexpected OTA app locations.")


def stage(root, run, lvgl):
    verify_lvgl(lvgl)
    check_partitions(root)
    manifest = fingerprint(root, source_paths(root))
    sketch = run / SKETCH_NAME
    app = sketch / "src/app"
    assets = sketch / "src/assets"
    lib = run / "libraries/lvgl"
    for directory in (app, assets, lib):
        directory.mkdir(parents=True, exist_ok=False)
    for rel in manifest:
        source = root / rel
        if rel.startswith(f"{SKETCH_DIR}/"):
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
    secrets_h = root / SKETCH_DIR / "rios_local_secrets.h"
    if secrets_h.is_file():
        shutil.copyfile(secrets_h, sketch / "rios_local_secrets.h")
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
    binary = run / f"out/{SKETCH_NAME}.ino.bin"
    elf = run / f"out/{SKETCH_NAME}.ino.elf"
    if not 0 < binary.stat().st_size <= OTA_BYTES or elf.stat().st_size <= 0:
        raise ValueError("Missing/invalid executable or image exceeds the 3.5 MiB OTA slot.")
    write_json(run / "target-build-evidence.json", {
        "scope": "Waveshare ESP32-S3-Touch-AMOLED-1.43C flashable firmware",
        "target_id": "waveshare_amoled_143c", "flashable": True,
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
                "--build-path", str(run / "out"), str(run / SKETCH_NAME)]
    with (run / "compile.log").open("w", encoding="utf-8") as log:
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              encoding="utf-8", errors="replace") as proc:
            for line in proc.stdout:
                print(line, end="", flush=True)
                log.write(line)
            if proc.wait():
                raise subprocess.CalledProcessError(proc.returncode, command)
    certify(root, run, FQBN, cli_version, CORE_VERSION)
    print(f"Build ready (flashable): {run / 'target-build-evidence.json'}")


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
        print(verify_board(root)["board_id"] + " OK (flashable devkit)")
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
