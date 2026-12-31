#!/usr/bin/env python3
"""Stage and fingerprint the Waveshare firmware; never flash automatically."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from compact_visual_assets import compact

LVGL_PIN = "c016f72d4c125098287be5e83c0f1abed4706ee5"
OTA_BYTES = 4 * 1024 * 1024
CORE_VERSION = "3.3.11"
FQBN = "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,FlashMode=qio,PartitionScheme=custom,USBMode=hwcdc,CDCOnBoot=cdc"
PROFILE = "device/boards/waveshare_146/profile.json"


def relative_key(path, root):
    return path.relative_to(root).as_posix()


def verify_board(root):
    profile = json.loads((root / PROFILE).read_text(encoding="utf-8"))
    if profile["board_id"] != "waveshare-esp32-s3-touch-lcd-1.46" or profile["flashable"] is not False:
        raise ValueError("Only the Waveshare development target is supported; physical validation pending")
    if profile["resolution"] != [412,412] or profile["logical_resolution"] != [466,466]:
        raise ValueError("Unexpected display geometry")
    header = (root / "device/boards/waveshare_146/bsp/rio_waveshare_146_map.h").read_text(encoding="utf-8")
    constants = {k:int(v,0) for k,v in re.findall(r"\b([a-z][a-z0-9_]*)\s*=\s*(0x[0-9a-f]+|[0-9]+)\b", header)}
    pins = profile["gpio"]
    expected = {"lcd_d0":46,"lcd_d1":45,"lcd_d2":42,"lcd_d3":41,"lcd_sck":40,"lcd_cs":21,"lcd_te":18,"backlight":5,
                "i2c_sda":11,"i2c_scl":10,"touch_int":4,"boot":0,"power_key":6,"power_hold":7,"battery_adc":8,
                "mic_bclk":15,"mic_ws":2,"mic_data":39,"spk_bclk":48,"spk_ws":38,"spk_data":47,
                "sd_miso":16,"sd_mosi":17,"sd_sck":14,"rtc_int":9}
    if pins != expected or any(constants.get(k)!=v for k,v in pins.items()):
        raise ValueError("Waveshare pin mismatch")
    if any(constants.get(k)!=v for group in ("i2c","expander") for k,v in profile[group].items()):
        raise ValueError("Waveshare expander/I2C mismatch")
    if any(profile["capabilities"][k] for k in ("heart_rate","gnss","crown_encoder","haptic")):
        raise ValueError("Unavailable hardware capability")
    return profile


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for part in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(part)
    return digest.hexdigest()


def native_app_sources(root):
    """Use the host's exact explicit manifest; reject omissions and duplicates."""
    manifest = root / "src/app-sources.txt"
    entries = [line.strip() for line in manifest.read_text(encoding="utf-8").splitlines()
               if line.strip() and not line.lstrip().startswith("#")]
    sources = set(entries)
    discovered = {relative_key(p, root) for p in (root / "src").rglob("*")
                  if p.is_file() and p.suffix in {".cpp", ".c", ".h"}}
    discovered.discard("src/platform/platform_host.cpp")
    if len(sources) != len(entries) or sources != discovered:
        raise ValueError("Native app source manifest mismatch")
    return [root / entry for entry in sorted(sources)]


def source_paths(root):
    for name in ("device/rtos/build-rtos.sh", "scripts/build_esp32s3.ps1", PROFILE,
                 "device/rtos/scripts/target_manifest.py", "device/rtos/scripts/firmware_budget.py",
                 "device/rtos/scripts/compact_visual_assets.py", "requirements-target.txt",
                 "device/rtos/waveshare_146/waveshare_146.ino",
                 "device/rtos/waveshare_146/partitions.csv", "device/rio_device_port.cpp",
                 "lv_conf.h"):
        yield root / name
    yield root / "assets/svg_design/rio_svg_assets.bin"
    yield root / "src/app-sources.txt"
    yield from native_app_sources(root)
    for folder, suffixes in (
        ("include", {".h"}),
        ("device/rtos/firmware", {".cpp", ".c", ".h"}),
        ("device/boards/waveshare_146/bsp", {".cpp", ".c", ".h"}),
        ("assets", {".h", ".inc", ".c", ".cpp"}),
    ):
        yield from sorted(p for p in (root / folder).iterdir()
                          if p.is_file() and p.suffix in suffixes
                          and p.name not in {"platform_host.cpp", "rio_host.h",
                                         "rio_ppg.cpp","rio_ppg_wire.cpp","rio_r30_wire.cpp","rio_sensor_hub.cpp"})


def fingerprint(root, paths):
    return {relative_key(p, root): sha(p) for p in sorted(set(paths))}


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8")


def staged_paths(run):
    return (p for folder in ("waveshare_146", "libraries")
            for p in (run / folder).rglob("*") if p.is_file())


def check_partitions(root):
    path = root / "device/rtos/waveshare_146/partitions.csv"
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
    data = {entry[0]: (entry[2],int(entry[3],0),int(entry[4],0)) for entry in entries if entry[1]=="data"}
    if data.get("rio_assets")!=("0x40",0x820000,0x7c0000) or data.get("rio_cfg")!=("nvs",0xfe0000,0x10000):
        raise ValueError("Incorrect Waveshare asset/config partitions.")
    if [int(entry[3], 0) for entry in apps] != [0x10000, 0x410000]:
        raise ValueError("Unexpected OTA app locations.")


def stage(root, run, lvgl):
    verify_lvgl(lvgl)
    check_partitions(root)
    manifest = fingerprint(root, source_paths(root))
    sketch = run / "waveshare_146"
    app = sketch / "src/app"
    assets = sketch / "src/assets"
    lib = run / "libraries/lvgl"
    for directory in (app, assets, lib):
        directory.mkdir(parents=True, exist_ok=False)
    for rel in manifest:
        source = root / rel
        if rel.startswith("device/rtos/waveshare_146/"):
            target = sketch / source.name
        elif rel in ("lv_conf.h", "src/app-sources.txt"):
            continue
        elif source.parent.name == "assets":
            target = assets / source.name
        elif rel.startswith(("src/", "include/", "device/rtos/firmware/", "device/boards/waveshare_146/bsp/")) or rel == "device/rio_device_port.cpp":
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
    compact(app, assets, lib / "src/font", run)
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
    binary = run / "out/waveshare_146.ino.bin"
    elf = run / "out/waveshare_146.ino.elf"
    if not 0 < binary.stat().st_size <= OTA_BYTES or elf.stat().st_size <= 0:
        raise ValueError("Missing/invalid executable or image exceeds the 4 MiB OTA slot.")
    from firmware_budget import enforce
    resources = enforce(run, binary.stat().st_size,
                        (root / "assets/svg_design/rio_svg_assets.bin").stat().st_size, OTA_BYTES)
    write_json(run / "target-build-evidence.json", {
        "resources": resources,
        "scope": "compile-only; NOT flashed or hardware tested",
        "target_id": "esp32s3_rtos_compile_only", "flashable": False,
        "board_id": profile["board_id"], "board_release": profile["release"],
        "board_profile_sha256": sha(root / PROFILE),
        "lvgl_commit": LVGL_PIN, "arduino_cli": cli_version, "esp32_core": core_version,
        "fqbn": fqbn, "ota_slot_bytes": OTA_BYTES, "image_bytes": binary.stat().st_size,
        "source_manifest_sha256": sha(run / "target-source-hashes.json"),
        "compact_visual": json.loads((run / "compact-visual-evidence.json").read_text()),
        "staged_manifest_sha256": sha(run / "staged-source-hashes.json"),
        "owner_config_partition": {"offset":"0xfe0000","bytes":65536},
        "asset_pack": {"offset":"0x820000","size":(root / "assets/svg_design/rio_svg_assets.bin").stat().st_size,"sha256":sha(root / "assets/svg_design/rio_svg_assets.bin")},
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
    command += ["compile", "--no-color", "--build-property", f"upload.maximum_size={OTA_BYTES}",
                "--build-property", "compiler.optimization_flags=-Oz", "--jobs", str(jobs),
                "--libraries", str(run / "libraries"), "--fqbn", FQBN,
                "--build-path", str(run / "out"), str(run / "waveshare_146")]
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
        print(verify_board(root)["board_id"] + " development target; physical validation pending")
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
