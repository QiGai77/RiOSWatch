"""Independent verification of the generated visual arena (does not require a board)."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile
import unittest
import zlib

from compact_visual_assets import Arena, MAX_ARENA, compact
from check_firmware_budget import SLOT_BYTES, MAX_PERCENT, check

ROOT = Path(__file__).resolve().parents[3]

class VisualPack(unittest.TestCase):
    def test_extraction_requires_exact_and_valid_array(self):
        a = Arena()
        text, offset, n = a.take('static const uint8_t a[]={1, 0x02, 255};\n', 'a', 'a')
        self.assertEqual((text, offset, n, bytes(a.raw)), ('\n',0,3,b'\x01\x02\xff'))
        self.assertEqual(a.put('b', b'\x03'),4)
        with self.assertRaises(ValueError): a.take('const uint8_t a[]={256};','a','bad')
        with self.assertRaises(ValueError): a.take('const uint8_t b[]={1};','a','missing')
        with self.assertRaises(ValueError): a.take('const uint8_t a[]={1};\nconst uint8_t a[]={2};','a','duplicate')

    def test_budget_boundary_and_evidence_mismatch(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);binary=root/'out/waveshare_146.ino.bin';binary.parent.mkdir()
            evidence=root/'target-build-evidence.json'
            max_bytes=SLOT_BYTES*MAX_PERCENT//100
            def write(size):
                binary.write_bytes(bytes(size))
                evidence.write_text(json.dumps(dict(target_id='esp32s3_rtos_compile_only',flashable=False,
                    ota_slot_bytes=SLOT_BYTES,image_bytes=size,artifacts={binary.name:hashlib.sha256(binary.read_bytes()).hexdigest()})))
            write(max_bytes);check(evidence)
            write(max_bytes+1)
            with self.assertRaisesRegex(ValueError,'exceeds budget'):check(evidence)
            write(max_bytes);binary.write_bytes(b'corrupt')
            with self.assertRaisesRegex(ValueError,'mismatch'):check(evidence)

    @unittest.skipUnless(os.environ.get('RIO_LVGL_DIR'),'set pinned RIO_LVGL_DIR for full arena verification')
    def test_real_pack_is_lossless_and_bounded(self):
        lvgl=Path(os.environ['RIO_LVGL_DIR'])
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); app=root/'app'; assets=root/'assets'; fonts=root/'fonts'; app.mkdir()
            shutil.copytree(ROOT/'assets',assets)
            shutil.copytree(lvgl/'src/font',fonts)
            # Replicate the canonical Arduino include rename.
            home=(ROOT/'src/ui/rio_home.cpp').read_text().replace('../assets/rio_seed_pixels.inc','../assets/rio_seed_pixels.h')
            (app/'rio_home.cpp').write_text(home)
            info=compact(app,assets,fonts,root)
            result=(app/'rio_compact_visual.cpp').read_text()
            packed=bytes(map(int,re.search(r'static const uint8_t packed\[\]=\{\n(.*?)\n\};',result,re.S)[1].replace('\n','').strip(',').split(',')))
            raw=zlib.decompress(packed)
            self.assertLessEqual(len(raw),MAX_ARENA)
            self.assertEqual(len(raw),info['raw_bytes'])
            self.assertEqual(len(packed),info['compressed_bytes'])
            self.assertEqual(hashlib.sha256(raw).hexdigest(),info['raw_sha256'])
            self.assertEqual(hashlib.sha256(packed).hexdigest(),info['compressed_sha256'])
            self.assertEqual(len(info['entries']),60)
            end=0
            for entry in info['entries']:
                start=entry['offset']; stop=start+entry['bytes']
                self.assertEqual(start%4,0)
                self.assertGreaterEqual(start,end)
                self.assertEqual(raw[end:start],b'\0'*(start-end))
                self.assertEqual(hashlib.sha256(raw[start:stop]).hexdigest(),entry['sha256'])
                end=stop
            self.assertEqual(end,len(raw))
            self.assertLess(len(packed),len(raw)*0.55)
            self.assertEqual(json.loads((root/'compact-visual-evidence.json').read_text()),info)
            with self.assertRaises(zlib.error):zlib.decompress(packed[:-1])
            self.assertIn('MALLOC_CAP_SPIRAM',result)
            self.assertIn('arena=base;',result)
            self.assertLess(result.index('std::memcmp(digest,expected_sha,32)'),result.index('arena=base;'))

if __name__=='__main__':unittest.main()
