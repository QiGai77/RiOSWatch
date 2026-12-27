"""Owner-controlled SDK: compile manifest and sign via EC P-256 key."""
import argparse,json,re,struct,hashlib
from pathlib import Path
from cryptography.hazmat.primitives import hashes,serialization
from cryptography.hazmat.primitives.asymmetric import ec
KINDS={"counter":1,"card":2,"calculator":3}
def safe(s,limit,required=False):
    if not isinstance(s,str) or len(s.encode("utf-8"))>limit or required and not s.strip() or any(ord(c)<32 or 127<=ord(c)<=159 or 0x200b<=ord(c)<=0x200f or 0x2028<=ord(c)<=0x202e or 0x2060<=ord(c)<=0x206f or ord(c)==0xfeff for c in s):raise ValueError("invalid display text")
    return s.encode("utf-8")
def pack(manifest,key):
    if not isinstance(manifest,dict) or set(manifest)-{"id","title","kind","permissions","body","initial"} or not all(k in manifest for k in ("id","title","kind","permissions")):raise ValueError("manifest fields")
    kind=KINDS.get(manifest["kind"]);id=manifest["id"]
    if kind is None or not isinstance(id,str) or not re.fullmatch("[a-z0-9][a-z0-9._-]{0,23}",id):raise ValueError("kind/id")
    initial=manifest.get("initial",0);permissions=manifest["permissions"]
    if type(initial)is not int or not 0<=initial<=9999 or permissions!=(["local_state"] if kind==1 else []) or kind!=1 and initial:raise ValueError("permission or initial value")
    id=id.encode("ascii");title=safe(manifest["title"],48,True);body=safe(manifest.get("body",""),160,kind==2)
    if not isinstance(key,ec.EllipticCurvePrivateKey) or not isinstance(key.curve,ec.SECP256R1):raise ValueError("P-256 key required")
    payload=struct.pack("<BBBBIHHH",1,kind,int(kind==1),0,initial,len(id),len(title),len(body))+id+title+body
    sig=key.sign(payload,ec.ECDSA(hashes.SHA256()))
    return b"RAP1"+struct.pack("<HH",len(payload),len(sig))+payload+hashlib.sha256(payload).digest()+sig
def main():
    p=argparse.ArgumentParser();p.add_argument("manifest");p.add_argument("--private-key",required=True);p.add_argument("--output",required=True)
    a=p.parse_args();m=json.loads(Path(a.manifest).read_text());key=serialization.load_pem_private_key(Path(a.private_key).read_bytes(),password=None)
    with Path(a.output).open("xb") as f:f.write(pack(m,key))
if __name__=="__main__":main()
