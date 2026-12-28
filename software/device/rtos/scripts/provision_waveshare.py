#!/usr/bin/env python3
"""Generate a private NVS config image, never flash or send it."""
import argparse, csv, getpass, os, pathlib, subprocess, tempfile, urllib.parse
def validated(ssid,password,origin,token,ca):
    u=urllib.parse.urlsplit(origin)
    if not 1<=len(ssid.encode())<=32 or len(password.encode())>63:
        raise ValueError("invalid WiFi field length")
    if u.scheme!="https" or not u.hostname or u.username or u.password or u.port==0 or u.query or u.fragment or u.path not in ("","/") or not origin.isascii():
        raise ValueError("gateway must be HTTPS origin, not a URL with path or credentials")
    if not token or len(token)>512 or any(ord(c)<33 or ord(c)>126 for c in token):
        raise ValueError("invalid gateway token")
    if "-----BEGIN CERTIFICATE-----" not in ca or "-----END CERTIFICATE-----" not in ca or len(ca)>16000:
        raise ValueError("CA must be a PEM certificate")
    if any("\x00" in s or "\n" in s or "\r" in s for s in (ssid,password,origin,token)):
        raise ValueError("invalid input")
    return {"ssid":ssid,"wifi_pass":password,"origin":origin.rstrip("/"),"token":token,"ca":ca}
def main():
    a=argparse.ArgumentParser(description=__doc__)
    a.add_argument("--generator",type=pathlib.Path,required=True,help="Espressif nvs_partition_gen.py")
    a.add_argument("--ca",type=pathlib.Path,required=True)
    a.add_argument("--output",type=pathlib.Path,required=True)
    args=a.parse_args()
    if args.output.exists():raise SystemExit("Refusing to overwrite an existing configuration")
    data=validated(input("Wi-Fi SSID: "),getpass.getpass("Wi-Fi password: "),input("Gateway HTTPS origin: "),getpass.getpass("Gateway bearer token: "),args.ca.read_text())
    # No secret in shell command, stdout or Git. Temporary source removed on exit.
    with tempfile.TemporaryDirectory(prefix="rios-ws146-") as tmp:
        tmp=pathlib.Path(tmp); pem=tmp/"ca.pem";pem.write_text(data.pop("ca"))
        cfg=tmp/"config.csv"
        with cfg.open("w",newline="",encoding="utf-8") as out:
            w=csv.writer(out);w.writerow(["key","type","encoding","value"]);w.writerow(["rios_ws146","namespace","",""])
            for k,v in data.items():w.writerow([k,"data","string",v])
            w.writerow(["ca","file","string",str(pem)])
        subprocess.run([os.sys.executable,str(args.generator.resolve()),"generate",str(cfg),str(args.output.resolve()),"0x10000"],check=True,stdout=subprocess.DEVNULL)
    os.chmod(args.output,0o600)
    print("Private config image created. Do not commit or share it. No flashing performed.")
if __name__=="__main__":main()
