import pathlib, tempfile, subprocess, sys, wave
with tempfile.TemporaryDirectory() as d:
    wav = pathlib.Path(d) / "silence.wav"
    bad = pathlib.Path(d) / "broken.wav"
    with wave.open(str(wav), "wb") as w:
        w.setparams((1, 2, 24000, 0, "NONE", ""))
        w.writeframes(bytes(2400))
    bad.write_bytes(wav.read_bytes()[:-1])
    subprocess.run([sys.argv[1], wav, bad], check=True)

    import json
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts"))
    from pack_local_music import pack
    manifest = wav.parent / "tracks.json"
    bundle = wav.parent / "packed"
    (wav.parent / "lines.lrc").write_text('[00:00.030]later\n[00:00.00]start', "utf8")
    (wav.parent / "cover.raw").write_bytes(bytes(72*72*2))
    manifest.write_text(json.dumps([{"wav": wav.name, "lrc": "lines.lrc", "cover": "cover.raw"}]))
    pack(manifest, bundle)
    header = (bundle / "playlist.h").read_text("utf8")
    assert "&rio_cover_0" in header
    assert header.index('{0, "start"}') < header.index('{30, "later"}')
    assert (bundle / "music/00.wav").read_bytes() == wav.read_bytes()
    if len(sys.argv) > 2:
        subprocess.run([sys.argv[2], "-std=c++17", "-fsyntax-only", "-x", "c++",
                        "-DLV_CONF_INCLUDE_SIMPLE", "-I"+sys.argv[3], "-I"+sys.argv[3]+"/include",
                        "-I"+sys.argv[4], "-"], input='#include "playlist.h"\n', text=True,
                       cwd=bundle, check=True)
    for invalid in (bad.name, __file__):
        manifest.write_text(json.dumps([{"wav": invalid}]))
        try:
            pack(manifest, wav.parent / "invalid")
        except ValueError:
            assert not (wav.parent / "invalid").exists()
        else:
            raise AssertionError("invalid file accepted")
