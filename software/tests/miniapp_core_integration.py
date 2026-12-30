import json,struct,hashlib,tempfile,subprocess,sys
from pathlib import Path
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives import hashes,serialization
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"sdk/miniapps"))
from pack import pack
with tempfile.TemporaryDirectory() as d:
 p=Path(d);key=ec.generate_private_key(ec.SECP256R1())
 pub=p/"pub.pem";pub.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,serialization.PublicFormat.SubjectPublicKeyInfo))
 a=pack(json.loads((ROOT/"sdk/miniapps/counter.json").read_text()),key)
 b=pack(json.loads((ROOT/"sdk/miniapps/card.json").read_text()),key)
 payload=bytearray(a[8:8+struct.unpack_from("<H",a,4)[0]]);payload[2]=0 # signed but invalid permissions
 sig=key.sign(bytes(payload),ec.ECDSA(hashes.SHA256()))
 invalid=b"RAP1"+struct.pack("<HH",len(payload),len(sig))+payload+hashlib.sha256(payload).digest()+sig
 foreign=pack(json.loads((ROOT/"sdk/miniapps/counter.json").read_text()),ec.generate_private_key(ec.SECP256R1()))
 for name,value in (("a",a),("b",b),("bad",invalid),("foreign",foreign)):(p/name).write_bytes(value)
 exe=p/"test"
 subprocess.run(["g++","-std=c++17","-I"+str(ROOT/"include"),str(ROOT/"src/services/rio_miniapp_core.cpp"),str(ROOT/"tests/miniapp_core_smoke.cpp"),"-lcrypto","-o",str(exe)],check=True)
 subprocess.run([str(exe),str(pub),*(str(p/n) for n in ("a","b","bad","foreign"))],check=True)
