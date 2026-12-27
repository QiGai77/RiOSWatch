"""Bounded companion operations. Nothing executes without the service's approval gate."""
from __future__ import annotations
import ctypes
import hashlib
import os
import re
import stat
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

MAX_TEXT = 65536
MAX_FRAME = 3 * 1024 * 1024
TEXT_SUFFIX = {".txt", ".md", ".json", ".csv", ".log"}

class ActionError(Exception): pass
class Cancelled(ActionError): pass

def check_cancel(event):
    if event.is_set(): raise Cancelled("Stopped before completion")

def exact(p, keys):
    if type(p) is not dict or set(p) != set(keys): raise ActionError("Invalid action parameters")

def name(s):
    if type(s) is not str or not 1 <= len(s) <= 128 or s.startswith(".") or any(c in s for c in "/\\:\x00") or any(ord(c)<32 for c in s):
        raise ActionError("Only a visible file basename in the selected directory is allowed")
    if Path(s).suffix.lower() not in TEXT_SUFFIX: raise ActionError("Unsupported text file extension")
    return s

def safe_directory(path):
    p = Path(path).absolute()
    if not p.is_dir() or p.is_symlink() or p.resolve()!=p or p == Path(p.anchor) or p == Path.home().absolute():
        raise ActionError("Choose a dedicated non-symlink directory (not a drive/home root)")
    # Reparse points/junctions are excluded on Windows as well as symlinks.
    for q in (p, *p.parents):
        st=q.lstat()
        if stat.S_ISLNK(st.st_mode) or getattr(st,"st_file_attributes",0) & getattr(stat,"FILE_ATTRIBUTE_REPARSE_POINT",0x400):
            raise ActionError("Reparse/symlink directories are not supported")
    return p

def safe_executable(path):
    p=Path(path)
    if not p.is_absolute() or not p.is_file() or p.is_symlink() or p.resolve()!=p:
        raise ActionError("Executable must be an explicit absolute, regular non-symlink path")
    if os.name=="nt" and p.suffix.lower()!=".exe": raise ActionError("Windows adapter requires a .exe")
    if not os.access(p,os.X_OK): raise ActionError("Executable cannot run")
    return p, digest_file(p)

def digest_file(p):
    h=hashlib.sha256()
    with open(p,"rb") as f:
        for block in iter(lambda:f.read(131072),b""): h.update(block)
    return h.hexdigest()

def minimal_env():
    # No service/API tokens inherit into the child process.
    keep={"PATH","SYSTEMROOT","WINDIR","TEMP","TMP","HOME","USERPROFILE","LOCALAPPDATA","LANG","LC_ALL","LD_LIBRARY_PATH"}
    return {k:v for k,v in os.environ.items() if k.upper() in keep}

class LocalFiles:
    def __init__(self,path):
        self.root=safe_directory(path)
        self.root_stat=self.root.stat()
        self.fd=None
        if os.name=="posix":
            self.fd=os.open(self.root, os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    def close(self):
        if self.fd is not None: os.close(self.fd); self.fd=None
    def _root_ok(self):
        # On Windows this is a dedicated, trusted folder, not a sandbox for a hostile concurrent local process.
        if safe_directory(self.root).stat() != self.root_stat:
            now=self.root.stat()
            if (now.st_dev,now.st_ino)!=(self.root_stat.st_dev,self.root_stat.st_ino): raise ActionError("Authorized directory replaced")
    def describe(self): return "Dedicated approved text-file directory"
    def list(self,event):
        check_cancel(event)
        if self.fd is None:self._root_ok()
        items=[]
        with os.scandir(self.fd if self.fd is not None else self.root) as it:
            for entry in it:
                check_cancel(event)
                if len(items)>=100:break
                try:
                    n=name(entry.name)
                    st=entry.stat(follow_symlinks=False)
                    if not stat.S_ISREG(st.st_mode) or getattr(st,"st_file_attributes",0)&0x400:continue
                    items.append({"name":n,"bytes":st.st_size})
                except (OSError,ActionError):continue
        return {"files":sorted(items,key=lambda x:x["name"]), "limit":100}
    def read(self,n,event):
        check_cancel(event); n=name(n)
        if self.fd is not None:
            flags=os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK
            try: fd=os.open(n,flags,dir_fd=self.fd)
            except OSError: raise ActionError("File unavailable or not a regular approved file")
        else:
            self._root_ok(); p=self.root/n
            try:
                st=p.lstat()
                if not stat.S_ISREG(st.st_mode) or p.resolve()!=p or getattr(st,"st_file_attributes",0)&0x400:
                    raise ActionError("File unavailable or unsafe")
                fd=os.open(p, os.O_RDONLY|getattr(os,"O_BINARY",0))
                now=os.fstat(fd)
                if (st.st_dev,st.st_ino)!=(now.st_dev,now.st_ino):
                    os.close(fd);raise ActionError("File replaced")
            except OSError: raise ActionError("File unavailable or unsafe")
        with os.fdopen(fd,"rb") as f:
            st=os.fstat(f.fileno())
            if not stat.S_ISREG(st.st_mode) or st.st_size>MAX_TEXT:raise ActionError("Not a regular text file within 64 KiB")
            b=f.read(MAX_TEXT+1)
            if len(b)>MAX_TEXT:raise ActionError("Text exceeds 64 KiB")
        check_cancel(event)
        try: content=b.decode("utf-8-sig")
        except UnicodeError:raise ActionError("Only UTF-8 text supported")
        return {"name":n,"bytes":len(b),"sha256":hashlib.sha256(b).hexdigest(),"text":content}

class FrameCapture:
    """Only the explicitly configured RiOS executable, with fixed demo framebuffer arguments."""
    def __init__(self,exe,artifact_dir):
        self.exe,self.exehash=safe_executable(exe)
        self.root=safe_directory(artifact_dir)
    def capture(self,proposal_id,event):
        check_cancel(event)
        if digest_file(self.exe)!=self.exehash:raise ActionError("RiOS executable changed; restart companion to re-authorize")
        p=self.root/proposal_id; p.mkdir(mode=0o700,exist_ok=False)
        image=p/"frame.png"; process=None; success=False
        try:
            process=subprocess.Popen([str(self.exe),"--demo","--output",str(image)],shell=False,cwd=p,env=minimal_env(),
                                      stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            deadline=time.monotonic()+10
            while process.poll() is None:
                check_cancel(event)
                if time.monotonic()>=deadline:raise ActionError("Frame render timed out")
                event.wait(0.03)
            if process.returncode!=0:raise ActionError("Frame renderer failed")
            check_cancel(event)
            if image.is_symlink() or image.resolve()!=image or not image.is_file():raise ActionError("Missing/unsafe framebuffer output")
            with open(image,"rb") as f: data=f.read(MAX_FRAME+1)
            if len(data)>MAX_FRAME: raise ActionError("Framebuffer exceeds maximum")
            if len(data)<33 or data[:8]!=b"\x89PNG\r\n\x1a\n" or data[12:16]!=b"IHDR" or struct.unpack(">II",data[16:24])!=(466,466):
                raise ActionError("Not a valid 466 x 466 RiOS PNG frame")
            success=True
            return {"source":"RiOS demo framebuffer", "artifact":{"name":"frame.png","bytes":len(data),"sha256":hashlib.sha256(data).hexdigest()}}
        finally:
            if process is not None and process.poll() is None:
                process.terminate()
                try:process.wait(timeout=2)
                except subprocess.TimeoutExpired:process.kill();process.wait(timeout=2)
            if not success:
                # Only our newly created proposal file/directory; never remove user input.
                try:image.unlink(missing_ok=True);p.rmdir()
                except OSError:pass
            # The only artifact returned by the service is one with a successful, verified proposal result.
    def artifact(self,proposal_id,expected):
        p=self.root/proposal_id/"frame.png"
        if not p.is_file() or p.is_symlink() or p.resolve()!=p or p.stat().st_size>MAX_FRAME:raise ActionError("Artifact unavailable")
        with open(p,"rb") as f:b=f.read(MAX_FRAME+1)
        if len(b)!=expected["bytes"] or hashlib.sha256(b).hexdigest()!=expected["sha256"]:raise ActionError("Artifact integrity mismatch")
        return b

class AdbStatus:
    """Optional, exact USB serial and fixed get-state command. No adb shell, tap, or full-screen capture."""
    def __init__(self,exe,serial):
        self.exe,self.exehash=safe_executable(exe)
        if not isinstance(serial,str) or not re.fullmatch(r"[A-Za-z0-9._-]{1,80}",serial):raise ActionError("Use an explicitly authorized USB device serial")
        self.serial=serial
    def status(self,event):
        check_cancel(event)
        if digest_file(self.exe)!=self.exehash:raise ActionError("ADB executable changed")
        # The only allowed argv. No shell. An operator must already have enabled USB debugging and authorized this PC.
        try:
            r=subprocess.run([str(self.exe),"-s",self.serial,"get-state"],shell=False,stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,env=minimal_env(),timeout=5,check=False)
        except (OSError,subprocess.TimeoutExpired):raise ActionError("ADB status unavailable")
        check_cancel(event)
        return {"device_state":"device" if r.returncode==0 and r.stdout.strip()==b"device" else "unavailable"}

class AdbAppTap(AdbStatus):
    """Owner-enabled USB only; one exact foreground package, upright display 0.

    Android's input command is globally delivered, not atomically package-targeted.
    Check foreground identity twice before/again after delivery; uncertain outcomes
    fail closed and must never be automatically retried. Keep the phone unattended
    by others and the approved app visibly open during an operator-approved tap.
    """
    MAX_ADB_OUTPUT=256*1024
    def __init__(self,exe,serial,package,width,height,runner=None):
        super().__init__(exe,serial)
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]{0,79}",serial):
            raise ActionError("Use an explicit USB device serial")
        if type(package) is not str or not 3<=len(package)<=160 or not re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*(?:[.][A-Za-z][A-Za-z0-9_]*)+",package):
            raise ActionError("Configure one exact Android package")
        if any(type(n) is not int or not 1<=n<=8192 for n in (width,height)):
            raise ActionError("Configure exact upright display width and height")
        self.package=package;self.width=width;self.height=height
        self.runner=runner or self._bounded_runner
        self.tap_lock=threading.Lock();self._tap_deadline=0.0
    def _bounded_runner(self,argv,event):
        """Cap stdout while the child runs, no shell, no hidden stderr/secret logs."""
        check_cancel(event);proc=None;buf=bytearray();over=threading.Event()
        try:
            proc=subprocess.Popen(argv,shell=False,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL,env=minimal_env())
            def collect():
                try:
                    while True:
                        b=proc.stdout.read(8192)
                        if not b:break
                        if len(buf)+len(b)>self.MAX_ADB_OUTPUT:over.set();break
                        buf.extend(b)
                except (OSError,ValueError):over.set()
            th=threading.Thread(target=collect,daemon=True);th.start();end=min(time.monotonic()+5,self._tap_deadline)
            while proc.poll() is None:
                check_cancel(event)
                if over.is_set() or time.monotonic()>=end:raise ActionError("ADB response unavailable or too large")
                event.wait(.02)
            th.join(1)
            if th.is_alive() or over.is_set():raise ActionError("ADB response unavailable or too large")
            check_cancel(event)
            return subprocess.CompletedProcess(argv,proc.returncode,stdout=bytes(buf))
        except OSError:raise ActionError("ADB unavailable")
        finally:
            if proc is not None:
                if proc.poll() is None:
                    proc.terminate()
                    try:proc.wait(timeout=1)
                    except subprocess.TimeoutExpired:proc.kill();proc.wait(timeout=2)
                if proc.stdout:proc.stdout.close()
    def _adb(self,parts,event):
        check_cancel(event)
        if time.monotonic()>=self._tap_deadline:raise ActionError("ADB operation deadline exceeded")
        if digest_file(self.exe)!=self.exehash:raise ActionError("ADB executable changed")
        argv=[str(self.exe),"-s",self.serial,*parts]
        try:r=self.runner(argv,event)
        except (OSError,subprocess.TimeoutExpired):raise ActionError("ADB unavailable")
        check_cancel(event)
        if r.returncode!=0 or type(r.stdout) is not bytes or len(r.stdout)>self.MAX_ADB_OUTPUT:
            raise ActionError("ADB lookup unavailable or too large")
        try:return r.stdout.decode("utf-8")
        except UnicodeError:raise ActionError("ADB response not recognized")
    def validate_coords(self,x,y):
        if type(x) is not int or type(y) is not int or not 0<=x<self.width or not 0<=y<self.height:
            raise ActionError("Tap outside configured upright display")
    def describe(self):
        return f"authorized USB serial: {self.serial}; foreground app: {self.package}; upright display 0 {self.width}x{self.height}"
    def _identity(self,event):
        if self._adb(["get-state"],event).strip()!="device" or self._adb(["get-serialno"],event).strip()!=self.serial:
            raise ActionError("Configured USB device unavailable")
        devpath=self._adb(["get-devpath"],event).strip()
        if not re.fullmatch(r"usb:[A-Za-z0-9:._/-]{1,120}",devpath):raise ActionError("USB transport not verified")
        # Every dynamic argv token comes exclusively from local startup configuration
        # and strict numeric coordinates, never from model-controlled text.
        pkg=self._adb(["shell","cmd","package","list","packages","-U",self.package],event)
        exact_uid=re.findall(r"(?m)^package:"+re.escape(self.package)+r"[ 	]+uid:([0-9]+)[ 	]*$",pkg)
        if len(exact_uid)!=1 or not 10000<=int(exact_uid[0])<100000:raise ActionError("Configured app UID not verified")
        if not re.search(r"(?m)^\s*mWakefulness=Awake\s*$",self._adb(["shell","dumpsys","power"],event)):
            raise ActionError("Phone not awake")
        policy=self._adb(["shell","dumpsys","window","policy"],event)
        if re.search(r"(?m)^[ \t]*mKeyguardShowing=true[ \t]*$",policy) or not (
          re.search(r"(?m)^[ \t]*mKeyguardShowing=false[ \t]*$",policy) or
          re.search(r"(?m)^[ \t]*KeyguardServiceDelegate[ \t]*:?[ \t]*\n(?:[^\n]*\n){0,6}[ \t]*showing=false[ \t]*$",policy)):
            raise ActionError("Unlock phone and make approved app visible")
        size=self._adb(["shell","wm","size"],event)
        physical=re.findall(r"(?m)^Physical size: ([0-9]+)x([0-9]+)\s*$",size)
        override=re.findall(r"(?m)^Override size: ([0-9]+)x([0-9]+)\s*$",size)
        if len(physical)!=1 or len(override)>1 or tuple(map(int,(override or physical)[0]))!=(self.width,self.height):
            raise ActionError("Display resolution changed")
        orient=re.findall(r"(?m)^\s*SurfaceOrientation:\s*([0-9]+)\s*$",self._adb(["shell","dumpsys","input"],event))
        if not orient or set(orient)!={"0"}:raise ActionError("Only verified upright orientation supported")
        activity=self._adb(["shell","dumpsys","activity","activities"],event)
        # Accept exact AOSP record forms, reject multiple resumed records or unknown format.
        resumed=re.findall(r"(?m)^[ \t]*(?:mResumedActivity\s*:|topResumedActivity=)\s*ActivityRecord\{([0-9a-fA-F]+)\s+u([0-9]+)\s+([A-Za-z0-9_.$]+/[A-Za-z0-9_.$]+)\s+t([0-9]+)[^\n]*$",activity)
        identities=set(resumed)
        if len(identities)!=1:raise ActionError("Foreground activity identity ambiguous")
        token,user,component,task=next(iter(identities))
        if user!="0":raise ActionError("Only owner user 0 supported")
        package,klass=component.split("/",1)
        if package!=self.package:raise ActionError("Bring the configured app to foreground yourself")
        focus=self._adb(["shell","dumpsys","window","windows"],event)
        focused=re.findall(r"(?m)^[ \t]*mCurrentFocus=Window\{([0-9a-fA-F]+)\s+u([0-9]+)\s+([A-Za-z0-9_.$]+/[A-Za-z0-9_.$]+)\}[^\n]*$",focus)
        if len(focused)!=1 or focused[0][1]!="0" or focused[0][2]!=component:
            raise ActionError("Foreground window does not match approved activity")
        return (devpath,exact_uid[0],token,component,task,focused[0][0])
    def tap(self,x,y,event):
        self.validate_coords(x,y);check_cancel(event)
        if not self.tap_lock.acquire(blocking=False):raise ActionError("Another Android tap is in progress")
        try:
            self._tap_deadline=time.monotonic()+15
            identity=self._identity(event)
            if self._identity(event)!=identity:raise ActionError("Foreground identity changed before tap")
            check_cancel(event)
            try:
                self._adb(["shell","input","-d","0","tap",str(x),str(y)],event)
                if self._identity(event)!=identity:raise ActionError("Foreground identity changed")
            except (ActionError,Cancelled):
                raise ActionError("Tap delivery uncertain; do not retry automatically")
            return {"dispatched":True,"package":self.package,
                    "note":"Tap delivery only; no confirmation of app operation"}
        finally:self.tap_lock.release()

class WindowsWindow:
    """Explicit local foreground window identity and client click only. Optional / Windows-only."""
    def __init__(self,hwnd,pid,title):
        if os.name!="nt":raise ActionError("Windows window adapter only works on Windows")
        if type(hwnd) is not int or type(pid) is not int or hwnd<=0 or pid<=0 or not title or len(title)>160:
            raise ActionError("Explicit window handle, PID, and exact title required")
        from ctypes import wintypes as w
        self.w=w; self.hwnd=w.HWND(hwnd);self.pid=pid;self.title=title
        self.u=ctypes.WinDLL("user32",use_last_error=True);self.k=ctypes.WinDLL("kernel32",use_last_error=True)
        self.u.IsWindow.argtypes=[w.HWND];self.u.IsWindow.restype=w.BOOL
        self.u.IsWindowVisible.argtypes=[w.HWND];self.u.IsWindowVisible.restype=w.BOOL
        self.u.GetForegroundWindow.argtypes=[];self.u.GetForegroundWindow.restype=w.HWND
        self.u.GetWindowThreadProcessId.argtypes=[w.HWND,ctypes.POINTER(w.DWORD)];self.u.GetWindowThreadProcessId.restype=w.DWORD
        self.u.GetWindowTextW.argtypes=[w.HWND,w.LPWSTR,ctypes.c_int];self.u.GetWindowTextW.restype=ctypes.c_int
        self.u.GetClientRect.argtypes=[w.HWND,ctypes.POINTER(w.RECT)];self.u.GetClientRect.restype=w.BOOL
        self.u.SendMessageTimeoutW.argtypes=[w.HWND,w.UINT,w.WPARAM,w.LPARAM,w.UINT,w.UINT,ctypes.POINTER(ctypes.c_size_t)]
        self.u.SendMessageTimeoutW.restype=w.LPARAM
        self.k.OpenProcess.argtypes=[w.DWORD,w.BOOL,w.DWORD];self.k.OpenProcess.restype=w.HANDLE
        self.k.GetProcessTimes.argtypes=[w.HANDLE,ctypes.POINTER(w.FILETIME),ctypes.POINTER(w.FILETIME),ctypes.POINTER(w.FILETIME),ctypes.POINTER(w.FILETIME)]
        self.k.GetProcessTimes.restype=w.BOOL
        self.k.CloseHandle.argtypes=[w.HANDLE];self.k.CloseHandle.restype=w.BOOL
        self.created=self._process_time();self._validate(False)
    def _process_time(self):
        w=self.w;h=self.k.OpenProcess(0x1000,False,self.pid)
        if not h:raise ActionError("Configured process not accessible")
        try:
            a,b,c,d=w.FILETIME(),w.FILETIME(),w.FILETIME(),w.FILETIME()
            if not self.k.GetProcessTimes(h,ctypes.byref(a),ctypes.byref(b),ctypes.byref(c),ctypes.byref(d)):raise ActionError("Cannot verify process identity")
            return a.dwHighDateTime,a.dwLowDateTime
        finally:self.k.CloseHandle(h)
    def _validate(self,foreground=True):
        w=self.w; pid=w.DWORD(); text=ctypes.create_unicode_buffer(256)
        if not self.u.IsWindow(self.hwnd) or not self.u.IsWindowVisible(self.hwnd):raise ActionError("Target window not visible")
        self.u.GetWindowThreadProcessId(self.hwnd,ctypes.byref(pid));self.u.GetWindowTextW(self.hwnd,text,len(text))
        if pid.value!=self.pid or text.value!=self.title or self._process_time()!=self.created:raise ActionError("Configured window identity changed")
        if foreground and self.u.GetForegroundWindow()!=self.hwnd.value:raise ActionError("Bring approved window to foreground yourself")
    def click(self,x,y,event):
        check_cancel(event);self._validate();r=self.w.RECT()
        if not self.u.GetClientRect(self.hwnd,ctypes.byref(r)) or not (0<=x<r.right and 0<=y<r.bottom):raise ActionError("Click outside target client")
        pos=(y<<16)|x;result=ctypes.c_size_t()
        # Send strictly to configured foreground window; no global cursor movement or typing.
        if not self.u.SendMessageTimeoutW(self.hwnd,0x201,1,pos,0x3,300,ctypes.byref(result)):raise ActionError("Click delivery uncertain; do not retry automatically")
        if not self.u.SendMessageTimeoutW(self.hwnd,0x202,0,pos,0x3,300,ctypes.byref(result)):raise ActionError("Click delivery uncertain; do not retry automatically")
        return {"dispatched":True,"note":"Delivery only, not confirmation of any app operation"}

class Adapters:
    def __init__(self,files=None,frames=None,adb=None,window=None):
        self.files=files;self.frames=frames;self.adb=adb;self.window=window
    def capabilities(self):
        out={}
        if self.files:out.update({"pc.list_text_files":{},"pc.read_text":{"name":"visible basename"}})
        if self.frames:out["pc.capture_rios_frame"]={}
        if self.adb:out["android.usb_status"]={}
        if isinstance(self.adb,AdbAppTap):out["android.app_tap"]={"x":f"integer 0..{self.adb.width-1}","y":f"integer 0..{self.adb.height-1}"}
        if self.window:out["windows.client_click"]={"x":"integer 0..32767","y":"integer 0..32767"}
        return out
    def validate(self,k,p):
        if k not in self.capabilities():raise ActionError("Capability disabled or unknown")
        if k=="pc.read_text":
            exact(p,["name"]);return {"name":name(p["name"])}
        if k=="android.app_tap":
            exact(p,["x","y"]);self.adb.validate_coords(p["x"],p["y"]);return {"x":p["x"],"y":p["y"]}
        if k=="windows.client_click":
            exact(p,["x","y"])
            if any(type(p[x]) is not int or not 0<=p[x]<=32767 for x in ("x","y")):raise ActionError("Invalid coordinates")
            return {"x":p["x"],"y":p["y"]}
        exact(p,[]);return {}
    def target(self,k):
        if k.startswith("pc.") and k!="pc.capture_rios_frame":return "approved text directory: "+str(self.files.root)
        if k=="pc.capture_rios_frame":return "RiOS demo framebuffer renderer SHA256 "+self.frames.exehash
        if k=="android.usb_status":return "configured authorized USB serial: "+self.adb.serial
        if k=="android.app_tap":return self.adb.describe()
        if k=="windows.client_click":return "visible foreground window: "+self.window.title+" (configured PID "+str(self.window.pid)+")"
        raise ActionError("Unknown target")
    def execute(self,k,p,proposal_id,event):
        if k=="pc.list_text_files":return self.files.list(event)
        if k=="pc.read_text":return self.files.read(p["name"],event)
        if k=="pc.capture_rios_frame":return self.frames.capture(proposal_id,event)
        if k=="android.usb_status":return self.adb.status(event)
        if k=="android.app_tap":return self.adb.tap(p["x"],p["y"],event)
        if k=="windows.client_click":return self.window.click(p["x"],p["y"],event)
        raise ActionError("Unknown action")
