"""Fail when the real ESP32-S3 application image exceeds 70% of its 4 MiB OTA slot."""
import argparse
import hashlib
import json
from pathlib import Path

SLOT_BYTES = 4 * 1024 * 1024
# Integer comparison avoids rounding a result above 70% down to 70.0%.
MAX_PERCENT = 70


def check(evidence_path):
    record = json.loads(evidence_path.read_text())
    if record.get('target_id') != 'esp32s3_rtos_compile_only' or record.get('flashable') is not False:
        raise ValueError('Expected the compile-only Waveshare ESP32-S3 evidence')
    if record.get('ota_slot_bytes') != SLOT_BYTES:
        raise ValueError('4 MiB application partition changed; cannot compare')
    image = evidence_path.parent/'out/waveshare_146.ino.bin'
    size = image.stat().st_size
    with image.open('rb') as data:
        sha = hashlib.file_digest(data, 'sha256').hexdigest()
    if size <= 0 or size != record.get('image_bytes') or sha != record['artifacts'][image.name]:
        raise ValueError('Image/evidence mismatch')
    if size * 100 > SLOT_BYTES * MAX_PERCENT:
        raise ValueError(f'Firmware exceeds budget: {size:,} B / {SLOT_BYTES:,} B ({size/SLOT_BYTES:.2%})')
    print(f'Firmware budget PASS: {size:,} B / {SLOT_BYTES:,} B ({size/SLOT_BYTES:.2%}), {SLOT_BYTES-size:,} B free')


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('evidence',type=Path);args=parser.parse_args();check(args.evidence)
