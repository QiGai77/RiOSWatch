"""Actual LVGL host panel snapshots and app-routing, no device or network."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import zlib

APPS = [
    (7,"SETTINGS","AGENT_SETTINGS"), (25,"CONNECTORS","APP_DETAIL"),
    (26,"SKILLS","APP_DETAIL"), (27,"AUTOMATIONS","APP_DETAIL"),
    (19,"FILES","DOCUMENTS"), (10,"NOTIFICATIONS","APP_DETAIL"),
    (0,"CLOCK","APP_DETAIL"), (2,"CALENDAR","APP_DETAIL"),
    (3,"ALARM","APP_DETAIL"), (4,"TIMER","APP_DETAIL"),
    (5,"STOPWATCH","APP_DETAIL"), (9,"WORLD_CLOCK","APP_DETAIL"),
    (23,"PHONE","APP_DETAIL"), (6,"MUSIC","MUSIC"),
    (13,"CAMERA","APP_DETAIL"), (1,"WEATHER","APP_DETAIL"),
    (11,"LEVEL","APP_DETAIL"), (15,"CALCULATOR","APP_DETAIL"),
    (16,"FLASHLIGHT","APP_DETAIL"), (17,"CONTROLS","APP_DETAIL"),
    (8,"BATTERY","APP_DETAIL"), (14,"ABOUT","APP_DETAIL"),
]
def check_png(path):
    data=path.read_bytes()
    assert data[:8]==b"\x89PNG\r\n\x1a\n" and struct.unpack(">II",data[16:24])==(412,412), path
    pos=8; chunks=[]
    while pos<len(data):
        n=struct.unpack(">I", data[pos:pos+4])[0]
        if data[pos+4:pos+8]==b"IDAT": chunks.append(data[pos+8:pos+8+n])
        pos+=n+12
    raw=zlib.decompress(b"".join(chunks));stride=412*3+1
    assert len(raw)==412*stride
    assert all(raw[y*stride]==0 for y in range(412))
    assert all(raw[y*stride+1+x*3:y*stride+4+x*3]==b"\0\0\0" for x,y in [(0,0),(411,0),(0,411),(411,411)])
    assert sum(bool(x) for x in raw)>1000, f"Blank render: {path}"
    return hashlib.sha256(raw).hexdigest()
def main():
    exe=Path(sys.argv[1]).resolve();dest=Path(sys.argv[2]).resolve();dest.mkdir(parents=True,exist_ok=True)
    script=["assert-page HOME","assert-state OFFLINE","snapshot 00-home.png"]
    files=["00-home.png"]
    for i,(app,name,page) in enumerate(APPS,1):
        img=f"{i:02d}-{name.lower()}.png";files.append(img)
        script+=["crown","assert-page HOME","dispatch APPS",f"dispatch DETAIL {app}",f"assert-page {page}"]
        if page!="AGENT_SETTINGS":script.append(f"assert-app {name}")
        if name=="CALENDAR":script.append("assert-calendar-widget")
        script+=[f"snapshot {img}"]
    script+=["crown","assert-page HOME","dispatch APPS"]
    for hidden in (12,18,20,21,22,24):
        script += [f"dispatch DETAIL {hidden}","assert-page APPS"]
    script+=["quit"]
    path=dest/"all-pages.txt";path.write_text("\n".join(script)+"\n")
    subprocess.run([str(exe),"--panel-pixels","--script",str(path)],cwd=dest,check=True,timeout=90)
    hashes={check_png(dest/f) for f in files}
    assert len(hashes)>=20, "Unexpected duplicate or stale page renders"
    corner=dest/"reject-corner.txt";corner.write_text("tap 0 0\nquit\n")
    run=subprocess.run([str(exe),"--panel-pixels","--script",str(corner)],cwd=dest,capture_output=True,text=True,timeout=15)
    assert run.returncode!=0 and "touch outside circular panel" in run.stderr+run.stdout,run
    print(f"PASS {len(files)} native 412x412 renders; all 22 supported apps, hidden app gates, circular touch rejection")
if __name__=="__main__":main()
