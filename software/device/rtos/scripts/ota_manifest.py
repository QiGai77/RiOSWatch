#!/usr/bin/env python3
"""Offline canonical RiOS OTA manifest. Never generates, stores or transmits signing key."""
import argparse, hashlib, pathlib, re, struct
p=argparse.ArgumentParser()
p.add_argument("--board",required=True);p.add_argument("--build",type=int,required=True);p.add_argument("--secure-version",type=int,required=True);p.add_argument("--image",type=pathlib.Path,required=True);p.add_argument("--out",type=pathlib.Path,required=True)
a=p.parse_args()
if not re.fullmatch(r"[A-Za-z0-9_-]{1,32}",a.board) or not 0<a.build<=0xffffffff or not 0<=a.secure_version<=0xffffffff: p.error("invalid board or version")
n=a.image.stat().st_size
if not 4096<=n<=4194304: p.error("image exceeds fixed 4MiB OTA slot")
raw=a.image.read_bytes()
if len(raw)!=n: p.error("image changed while reading")
manifest=b"RIOOTA3\\0"+a.board.encode().ljust(32,b"\\0")+struct.pack("<III",a.build,n,a.secure_version)+hashlib.sha256(raw).digest()+bytes(12)
assert len(manifest)==96
with a.out.open("xb") as o:o.write(manifest)
print("Canonical manifest:",a.out,"SHA256:",hashlib.sha256(raw).hexdigest())
print("Sign locally: openssl dgst -sha256 -sign /secure/offline-key.pem -out manifest.sig",a.out)
