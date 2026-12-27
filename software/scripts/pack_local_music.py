"""Package only explicitly named owner files for the watch VFS."""
import argparse
import json
from pathlib import Path
import re
import shutil
import struct
import tempfile


def literal(value):
    if not isinstance(value, str) or len(value.encode()) > 240 or any(ord(c) < 32 for c in value):
        raise ValueError("expected a short single-line string")
    return json.dumps(value, ensure_ascii=False)


def timed_text(path):
    if path.stat().st_size > 131072:
        raise ValueError("LRC exceeds 128 KiB")
    lines = []
    for line in path.read_text("utf-8-sig").splitlines():
        if not line.strip():
            continue
        m = re.fullmatch(r"\[(\d{1,3}):([0-5]\d)(?:\.(\d{1,3}))?\](.*)", line)
        if not m or len(lines) >= 512:
            raise ValueError("expected up to 512 single timestamp LRC lines")
        ms = (int(m[1])*60 + int(m[2]))*1000 + int((m[3] or "").ljust(3, "0"))
        lines.append((ms, literal(m[4])))
    return sorted(lines, key=lambda entry: entry[0])


def pack(manifest, output):
    def selected(name):
        path = (manifest.parent / name).resolve()
        if not path.is_relative_to(manifest.parent.resolve()) or not path.is_file():
            raise ValueError("select regular files under the manifest directory")
        return path

    if output.exists() or manifest.stat().st_size > 65536:
        raise ValueError("use a new directory and a manifest under 64 KiB")
    items = json.loads(manifest.read_text("utf-8-sig"))
    if not isinstance(items, list) or not 1 <= len(items) <= 32:
        raise ValueError("select 1 to 32 tracks")
    header = ["#pragma once", '#include "rio_local_music.h"']
    tracks = []
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        folder = Path(tmp) / "bundle"
        (folder / "music").mkdir(parents=True)
        for i, item in enumerate(items):
            if not isinstance(item, dict) or set(item) - {"wav", "title", "artist", "lrc", "cover"}:
                raise ValueError("unknown track fields")
            source = selected(item["wav"])
            size = source.stat().st_size - 44
            with source.open("rb") as f:
                if not 0 < size <= 128*1024*1024 or size % 2 or f.read(44) != struct.pack(
                    "<4sI8sIHHIIHH4sI", b"RIFF", size+36, b"WAVEfmt ", 16, 1, 1,
                    24000, 48000, 2, 16, b"data", size
                ):
                    raise ValueError("requires canonical 24 kHz mono PCM16 WAV")
            name = f"{i:02d}.wav"
            shutil.copyfile(source, folder / "music" / name)
            lines = timed_text(selected(item["lrc"])) if "lrc" in item else []
            label = "nullptr"
            if lines:
                label = f"rio_words_{i}"
                header.append(f"static const RioLyric {label}[] = {{")
                header.extend(f"    {{{ms}, {text}}}," for ms, text in lines)
                header.append("};")
            cover = "nullptr"
            if "cover" in item:
                art = selected(item["cover"])
                if art.stat().st_size != 72*72*2:
                    raise ValueError("expected 72x72 RGB565 little-endian cover")
                name_art = f"rio_cover_{i}"
                data = art.read_bytes()
                header.extend(['#include "lvgl.h"', f"alignas(4) static const uint8_t {name_art}_data[] = {{"])
                for pos in range(0, len(data), 24):
                    header.append("    " + ",".join(map(str, data[pos:pos+24])) + ",")
                header.extend(["};", f"static const lv_image_dsc_t {name_art} = [] {{",
                               "    lv_image_dsc_t d{};",
                               "    d.header.magic = LV_IMAGE_HEADER_MAGIC;",
                               "    d.header.cf = LV_COLOR_FORMAT_RGB565;",
                               "    d.header.w = d.header.h = 72;",
                               "    d.header.stride = 144;",
                               f"    d.data = {name_art}_data;",
                               f"    d.data_size = sizeof({name_art}_data);",
                               "    return d;", "}();"])
                cover = "&" + name_art
            fields = [literal("/music/"+name), literal(item.get("title", source.stem)),
                      literal(item.get("artist", "")), cover, label, str(len(lines))]
            tracks.append("    {" + ", ".join(fields) + "},")
        header += ["static const RioLocalTrack rio_tracks[] = {", *tracks, "};"]
        (folder / "playlist.h").write_text("\n".join(header)+"\n", encoding="utf8")
        folder.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    pack(args.manifest, args.output)
