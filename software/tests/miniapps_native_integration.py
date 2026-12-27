"""Actual SDL-free LVGL host UI, signed ephemeral SDK packages and atomic storage restart."""
import json,tempfile,subprocess,sys
from pathlib import Path
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives import serialization
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/"sdk/miniapps"))
from pack import pack
exe=Path(sys.argv[1]).resolve();out=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else ROOT/"miniapps-preview";out.mkdir(parents=True,exist_ok=True)
with tempfile.TemporaryDirectory() as d:
 p=Path(d);key=ec.generate_private_key(ec.SECP256R1());pub=p/"pub.pem";pub.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,serialization.PublicFormat.SubjectPublicKeyInfo))
 store=p/"registry.db"
 for kind in ("counter","card","calculator"):
  (p/(kind+".rioapp")).write_bytes(pack(json.loads((ROOT/"sdk/miniapps"/(kind+".json")).read_text()),key))
 def run(lines,name,import_name=None,expected=0):
  script=p/(name+".txt");script.write_text("\n".join(lines)+"\nquit\n")
  cmd=[str(exe),"--app-pubkey",str(pub),"--app-store",str(store),"--script",str(script)]
  if import_name:cmd+=["--app-import",str(p/(import_name+".rioapp"))]
  r=subprocess.run(cmd,cwd=out,text=True,capture_output=True,timeout=20)
  assert r.returncode==expected,r.stdout+"\n"+r.stderr
  print(r.stdout)
 run(["dispatch APPS","dispatch DETAIL 22","assert-page MINI_APPS","assert-mini-apps 0","tap 233 338","snapshot install-review.png","tap 310 368","assert-mini-apps 1","snapshot installed-list.png","tap 233 139","tap 343 245","tap 343 245","assert-mini-counter studio.counter 2","snapshot counter.png"],"install","counter")
 run(["dispatch DETAIL 22","assert-mini-apps 1","assert-mini-counter studio.counter 2","tap 233 338","tap 310 368","assert-mini-apps 2","tap 233 202","snapshot card.png"],"card","card")
 run(["dispatch DETAIL 22","assert-mini-apps 2","tap 233 338","tap 310 368","assert-mini-apps 3","tap 233 264","tap 198 252","tap 355 252","snapshot calculator.png"],"calc","calculator")
 run(["dispatch DETAIL 22","assert-mini-apps 3","tap 233 139","tap 233 375","snapshot uninstall-review.png","tap 310 370","assert-mini-apps 2"],"remove")
 run(["dispatch DETAIL 22","assert-mini-apps 2","snapshot restart-list.png"],"restart")
 bad=bytearray((p/"counter.rioapp").read_bytes());bad[20]^=1;(p/"tampered.rioapp").write_bytes(bad)
 run(["dispatch DETAIL 22"],"tamper","tampered",expected=1)
 print("native mini apps actual install/run/restart/remove/tampered signature PASS")
