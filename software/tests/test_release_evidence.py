"""Do not relabel stale or changed host reports as current revision evidence."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zlib
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from scripts import release_evidence as evidence
from scripts import evidence_identity
from waveshare_all_pages import APPS, check_png


def write_json(path, value):
    path.write_text(json.dumps(value))


def chunk(kind, data):
    body=kind+data
    return struct.pack('>I',len(data))+body+struct.pack('>I',zlib.crc32(body)&0xffffffff)


class EvidenceTest(unittest.TestCase):
    def test_ci_report_paths_are_repository_relative_not_subdirectory_relative(self):
        with tempfile.TemporaryDirectory() as temp:
            repo=Path(temp);software=repo/"software";software.mkdir()
            subprocess.run(["git","init","-q",str(repo)],check=True)
            (software/"entry.py").write_text("x=1\n")
            (repo/"README.md").write_text("fixture\n")
            subprocess.run(["git","-C",str(repo),"add","."],check=True)
            subprocess.run(["git","-C",str(repo),"-c","user.name=Fixture","-c","user.email=fixture@example.invalid","commit","-qm","fixture"],check=True)
            (software/"tasks50.json").write_text("{}")
            (software/"host-evidence.zip").write_bytes(b"fixture")
            with patch.object(evidence_identity,"ROOT",software):
                self.assertFalse(evidence_identity.snapshot()["tracked_dirty"])
                (software/"shadow.py").write_text("x=2\n")
                self.assertEqual(evidence_identity.snapshot()["dirty_paths"],["software/shadow.py"])
                (software/"shadow.py").unlink()
                (repo/"README.md").write_text("changed\n")
                self.assertEqual(evidence_identity.snapshot()["dirty_paths"],["README.md"])


    def test_stale_report_and_modified_capture_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);dest=root/'waveshare-all';dest.mkdir()
            binary=root/'rios_watch';binary.write_bytes(b'host fixture')
            tasks=root/'tasks50.json';frames=dest/'frames.json';meta=dest/'frames-meta.json'
            identity=dict(checkout='a'*40,tracked_dirty=False)
            names=(evidence.ROOT/'benchmarks/tasks50.txt').read_text().splitlines()
            report=dict(version=(evidence.ROOT/'VERSION').read_text().strip(),scope='local fixtures',
                        **identity,passed=True,tasks=[dict(task=name,status='passed',seconds=0.1) for name in names])
            write_json(tasks,report)
            raw=bytearray((412*3+1)*412)
            for y in range(1,411):raw[y*(412*3+1)+4:y*(412*3+1)+10]=b'\x80'*6
            png=b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',412,412,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw))+chunk(b'IEND',b'')
            captures=['00-home.png','battery-fresh.png','battery-invalid.png','level-fresh.png','level-stale.png']+[f'{i:02d}-{name.lower()}.png' for i,(_,name,_) in enumerate(APPS,1)]
            for name in captures:(dest/name).write_bytes(png)
            write_json(frames,{name:check_png(dest/name) for name in captures})
            metadata=dict(**identity,scope='native host panel',frames_sha256=hashlib.sha256(frames.read_bytes()).hexdigest(),host_binary_sha256=hashlib.sha256(binary.read_bytes()).hexdigest())
            write_json(meta,metadata)
            with patch.object(evidence,'snapshot',return_value=identity):
                evidence.bundle(tasks,frames,root/'valid.zip')
                report['checkout']='b'*40;write_json(tasks,report)
                with self.assertRaisesRegex(ValueError,'mismatched'):evidence.bundle(tasks,frames,root/'stale.zip')
                report['checkout']=identity['checkout'];write_json(tasks,report)
                binary.write_bytes(b'changed')
                with self.assertRaisesRegex(ValueError,'host binary'):evidence.bundle(tasks,frames,root/'changed-exe.zip')
                binary.write_bytes(b'host fixture')
                raw[10000]^=1
                # Valid PNG, same dimensions, different rendered pixels.
                (dest/'00-home.png').write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',412,412,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw))+chunk(b'IEND',b''))
                with self.assertRaisesRegex(ValueError,'integrity mismatch'):evidence.bundle(tasks,frames,root/'changed-png.zip')
            with patch.object(evidence,'snapshot',return_value=dict(identity,tracked_dirty=True)):
                with self.assertRaisesRegex(ValueError,'tracked source changes'):evidence.bundle(tasks,frames,root/'dirty.zip')

if __name__=='__main__':unittest.main()
