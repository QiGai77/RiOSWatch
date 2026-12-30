"""Bounded owner-authorized RiOS resource browser and document viewport renderer.
No HTTP listener, external service, shell execution, or arbitrary path supplied by watch.
Caller MUST authenticate the owner and verify X-RIO-Session before invoking methods.
"""
from __future__ import annotations
import hashlib,hmac,io,json,os,re,secrets,shutil,signal,sqlite3,stat,subprocess,tempfile,time,weakref,xml.etree.ElementTree as ET,zipfile
from collections import OrderedDict
from contextlib import closing
from dataclasses import dataclass
from pathlib import Path
from PIL import Image,ImageDraw,ImageFont
import fitz

MAX_SOURCE=16*1024*1024
MAX_TEXT=256*1024
MAX_PAGES=64
MAX_IMAGE_PIXELS=16_000_000
MAX_ENTRIES=512
MAX_NODES=2048
SIZES=(160,240,320,466)
FORMATS={
 ".pdf":"pdf",".docx":"word",".pptx":"slides",".xlsx":"sheet",
 ".png":"image",".jpg":"image",".jpeg":"image",".webp":"image",
 **{x:"code" for x in (".py",".c",".h",".cpp",".hpp",".js",".ts",".json",".html",".css",".v",".sv",".ino",".sh",".yaml",".yml",".xml")},
 **{x:"text" for x in (".txt",".md",".csv",".tsv",".log",".rtf.txt",".sha256")}
}
ICONS={"directory":"folder","pdf":"pdf","word":"word","slides":"slides","sheet":"sheet","image":"image","code":"code","text":"document","unsupported":"file"}
class PreviewError(Exception):
    def __init__(self,code,status=400):super().__init__(code);self.code=code;self.status=status
def check_name(s):
    if not isinstance(s,str) or not 1<=len(s.encode("utf-8"))<=200 or s.startswith(".") or s in (".","..") or any(ord(c)<32 or ord(c)==127 or c in "/\\\0" for c in s):
        raise PreviewError("invalid_name")
    return s
def kind(name):return FORMATS.get(Path(name).suffix.lower(),"unsupported")
def realdir(root):
    p=Path(root).resolve(strict=True)
    if not p.is_dir():raise PreviewError("invalid_root")
    return p
def open_relative(root,parts, directory=False, *, root_identity=None):
    """Use no-follow directory FDs, not path-prefix comparison; Linux target."""
    if not hasattr(os,"O_NOFOLLOW"):raise PreviewError("strict_path_unsupported",503)
    try:fd=os.open(root,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    except OSError:raise PreviewError("source_unavailable",404) from None
    try:
        if root_identity is not None:
            # A newly renamed directory at the same path was not the root
            # originally authorized by the owner. Validate the opened FD, not
            # a separate path stat that could race replacement.
            st=os.fstat(fd)
            if (st.st_dev,st.st_ino)!=root_identity:raise PreviewError("source_unavailable",404)
        for i,part in enumerate(parts):
            check_name(part)
            last=i==len(parts)-1
            flags=os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK
            if not last or directory:flags|=os.O_DIRECTORY
            nxt=os.open(part,flags,dir_fd=fd);os.close(fd);fd=nxt
        st=os.fstat(fd)
        if directory:
            if not stat.S_ISDIR(st.st_mode):raise PreviewError("not_directory")
        elif not stat.S_ISREG(st.st_mode) or not 0<st.st_size<=MAX_SOURCE:raise PreviewError("invalid_source")
        return fd
    except (OSError,PreviewError) as e:
        os.close(fd)
        if isinstance(e,PreviewError):raise
        raise PreviewError("source_unavailable",404) from None
def stable_kind(name,mode):return "directory" if stat.S_ISDIR(mode) else kind(name)

class Explorer:
    """Owner explicitly constructs with a dedicated root. Client sees opaque node IDs only."""
    def __init__(self,root,epoch):
        if type(epoch)is not int or epoch<=0:raise PreviewError("bad_epoch")
        self.root=realdir(root);self.epoch=epoch;self.secret=secrets.token_bytes(32);self.nodes=OrderedDict()
        fd=open_relative(self.root,(),True)
        try:
            st=os.fstat(fd);self.root_identity=(st.st_dev,st.st_ino)
        except BaseException:
            os.close(fd);raise
        # Retain the original directory inode for the session. Otherwise a
        # deleted root's inode could be reused and pass an identity check.
        self._root_guard=weakref.finalize(self,os.close,fd)
        self.root_id=self._id((),True)
    def close(self):
        self._root_guard()
    def _id(self,parts,is_dir):
        key=hmac.new(self.secret,json.dumps([parts,is_dir],ensure_ascii=False).encode(),hashlib.sha256).hexdigest()[:32]
        if key not in self.nodes:
            if len(self.nodes)>=MAX_NODES:
                evict=next((k for k,v in self.nodes.items() if v[0]),None)
                if evict is None:raise PreviewError("node_limit",429)
                del self.nodes[evict]
            self.nodes[key]=(parts,is_dir)
        self.nodes.move_to_end(key)
        return key
    def _node(self,epoch,node,want_dir):
        if epoch!=self.epoch:raise PreviewError("session_mismatch",409)
        if not self._root_guard.alive:raise PreviewError("source_unavailable",404)
        record=self.nodes.get(node) if isinstance(node,str) else None
        if not record or record[1]!=want_dir:raise PreviewError("node_not_found",404)
        self.nodes.move_to_end(node)
        return record[0]
    def list(self,epoch,node,page=0,limit=8):
        parts=self._node(epoch,node,True)
        if type(page)is not int or page<0 or type(limit)is not int or not 1<=limit<=12:raise PreviewError("bad_page")
        fd=open_relative(self.root,parts,True,root_identity=self.root_identity);rows=[]
        try:
            with os.scandir(fd) as it:
                scanned=0
                for e in it:
                    scanned+=1
                    if scanned>MAX_ENTRIES:raise PreviewError("directory_limit",413)
                    try:name=check_name(e.name);st=e.stat(follow_symlinks=False)
                    except (PreviewError,OSError):continue
                    if not (stat.S_ISDIR(st.st_mode) or stat.S_ISREG(st.st_mode)):continue
                    isdir=stat.S_ISDIR(st.st_mode)
                    k=stable_kind(name,st.st_mode)
                    rows.append((not isdir,name.casefold(),name,isdir,k,st.st_size))
        finally:os.close(fd)
        rows.sort(key=lambda x:x[:3]);total=len(rows)
        maxpage=max(1,(total+limit-1)//limit)
        if page>=maxpage:raise PreviewError("page_out_of_range",404)
        entries=[]
        for _,_,name,isdir,k,size in rows[page*limit:(page+1)*limit]:
            entries.append({"id":self._id(parts+(name,),isdir),"name":name,"kind":k,"icon":ICONS[k],
              "size":0 if isdir else size,"previewable":not isdir and k!="unsupported" and 0<size<=MAX_SOURCE})
        return {"root_id":self.root_id,"directory_id":node,"parent_id":self._id(parts[:-1],True) if parts else None,
             "page":page,"pages":maxpage,"total":total,"entries":entries}
    def open(self,epoch,node):
        parts=self._node(epoch,node,False)
        if not parts or kind(parts[-1])=="unsupported":raise PreviewError("unsupported_format",415)
        return open_relative(self.root,parts,root_identity=self.root_identity),parts[-1]

def _decode_rels_xml(raw):
    if raw.startswith(b"\xff\xfe") or raw.startswith(b"\xfe\xff"):
        return raw.decode("utf-16")
    if raw.startswith(b"\xef\xbb\xbf"):
        return raw[3:].decode("utf-8")
    try:
        return raw.decode("utf-8")
    except UnicodeDecodeError:
        raise PreviewError("invalid_office") from None

def verify_ooxml(source):
    try:
        with zipfile.ZipFile(source) as z:
            infos=z.infolist()
            if len(infos)>2048 or sum(i.file_size for i in infos)>128*1024*1024:raise PreviewError("archive_limit",413)
            for i in infos:
                path=i.filename.replace("\\","/");low=path.lower()
                if path.startswith("/") or ".." in path.split("/") or i.flag_bits&1 or (i.external_attr>>16)&0o170000==0o120000:
                    raise PreviewError("unsafe_archive")
                low_norm="/"+low.lstrip("/")
                if any(x in low_norm for x in ("vbaproject","/embeddings/","/externallinks/","/activex/","/customui/")):raise PreviewError("active_document")
                if i.file_size>32*1024*1024 or (i.file_size>1024*1024 and i.compress_size*200<i.file_size):raise PreviewError("archive_limit",413)
                if low.endswith(".rels"):
                    if i.file_size>512*1024:raise PreviewError("archive_limit",413)
                    with z.open(i) as relf:
                        raw=relf.read(512*1024+1)
                    if len(raw)>512*1024 or len(raw)!=i.file_size:raise PreviewError("archive_limit",413)
                    text=_decode_rels_xml(raw)
                    if re.search(r"<!(?:DOCTYPE|ENTITY)\b",text,re.I):raise PreviewError("invalid_office")
                    try:root=ET.fromstring(text)
                    except ET.ParseError:raise PreviewError("invalid_office") from None
                    for elem in root.iter():
                        for k,v in elem.attrib.items():
                            if k.split("}")[-1].lower()=="targetmode" and v.strip().lower()=="external":
                                raise PreviewError("external_relationship")
    except (zipfile.BadZipFile,OSError):raise PreviewError("invalid_office") from None

def office_to_pdf(src,work):
    exe=shutil.which("soffice") or shutil.which("libreoffice")
    if not exe:raise PreviewError("office_converter_unavailable",503)
    verify_ooxml(src)
    profile=work/"profile";user=profile/"user";user.mkdir(parents=True)
    # Macro security highest, no external link updates; OOXML external relationships and active embeds already rejected.
    (user/"registrymodifications.xcu").write_text('''<?xml version="1.0" encoding="UTF-8"?><oor:items xmlns:oor="http://openoffice.org/2001/registry">
<item oor:path="/org.openoffice.Office.Common/Security/Scripting"><prop oor:name="MacroSecurityLevel" oor:op="fuse"><value>3</value></prop></item>
<item oor:path="/org.openoffice.Office.Common/Load"><prop oor:name="UpdateMode" oor:op="fuse"><value>0</value></prop></item>
</oor:items>''')
    out=work/"render";out.mkdir()
    # Never forward API keys, auth cookies, proxy or arbitrary loader settings.
    # The converter receives only a private profile/temp/cache and system paths.
    tmp=work/"tmp";tmp.mkdir()
    env={"PATH":os.defpath,"HOME":str(work),"TMPDIR":str(tmp),"TMP":str(tmp),"TEMP":str(tmp),
         "XDG_CONFIG_HOME":str(work/"config"),"XDG_DATA_HOME":str(work/"data"),
         "XDG_CACHE_HOME":str(work/"cache"),"LANG":"C.UTF-8","LC_ALL":"C.UTF-8"}
    cmd=[exe,"--headless","--nologo","--nodefault","--nolockcheck","--nofirststartwizard","-env:UserInstallation="+profile.as_uri(),
         "--convert-to","pdf","--outdir",str(out),str(src)]
    p=subprocess.Popen(cmd,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,env=env,start_new_session=True)
    try:rc=p.wait(timeout=30)
    except subprocess.TimeoutExpired:
        os.killpg(p.pid,signal.SIGKILL);p.wait();raise PreviewError("conversion_timeout",503) from None
    target=out/(src.stem+".pdf")
    if rc or not target.is_file() or not 0<target.stat().st_size<=32*1024*1024:raise PreviewError("office_conversion_failed",422)
    return target

def pdf_count(path):
    try:
        with fitz.open(path) as doc:
            if not doc.is_pdf or doc.needs_pass or not 1<=doc.page_count<=MAX_PAGES:raise PreviewError("unsupported_pdf")
            return doc.page_count
    except (RuntimeError,ValueError,fitz.FileDataError):raise PreviewError("invalid_pdf",422) from None

def font(size,mono=False):
    # Known installed fonts, CJK when present. No download or external retrieval.
    paths=("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc","/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf" if mono else "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
    for f in paths:
        if Path(f).is_file():
            return ImageFont.truetype(f,size)
    return ImageFont.load_default(size=size)
def text_pages(path):
    if path.stat().st_size>MAX_TEXT:raise PreviewError("text_limit",413)
    try:s=path.read_text(encoding="utf-8-sig")
    except UnicodeError:raise PreviewError("text_not_utf8",415) from None
    s=s.replace("\r\n","\n").replace("\r","\n").replace("\t","    ")
    if any(ord(x)<32 and x!="\n" for x in s):raise PreviewError("binary_text",415)
    f=font(16,True);lines=[]
    for line in s.split("\n"):
        if not line:lines.append("");continue
        part=""
        for c in line:
            if part and f.getlength(part+c)>294:lines.append(part);part=c
            else:part+=c
        lines.append(part)
        if len(lines)>MAX_PAGES*15:raise PreviewError("text_page_limit",413)
    return [lines[i:i+15] for i in range(0,len(lines),15)] or [[""]]
def sheet_pages(path):
    # Read-only table view: real workbook values and formula text, no recalculation.
    from openpyxl import load_workbook
    from openpyxl.utils import get_column_letter
    verify_ooxml(path)
    try:
        wb=load_workbook(path,read_only=True,data_only=False,keep_links=False)
        pages=[]
        try:
            if not 1<=len(wb.worksheets)<=16:raise PreviewError("sheet_limit",413)
            for ws in wb.worksheets:
                nr,nc=ws.max_row or 0,ws.max_column or 0
                if nr>240 or nc>32 or nr*nc>5000:raise PreviewError("sheet_limit",413)
                if not nr or not nc:continue
                rows=list(ws.iter_rows(min_row=1,max_row=nr,min_col=1,max_col=nc,values_only=True))
                for col in range(0,nc,3):
                    for row in range(0,nr,10):
                        vals=[]
                        for i in range(row,min(nr,row+10)):
                            vals.append([str(v) if v is not None else "" for v in rows[i][col:col+3]])
                        pages.append({"title":ws.title,"row":row+1,"columns":[get_column_letter(c+1) for c in range(col,min(col+3,nc))],"values":vals})
                        if len(pages)>MAX_PAGES:raise PreviewError("sheet_page_limit",413)
        finally:wb.close()
        return pages or [{"title":"Empty workbook","row":1,"columns":[],"values":[]}]
    except PreviewError:raise
    except Exception:raise PreviewError("invalid_sheet",422) from None

def sheet_image(page):
    image=Image.new("RGB",(320,320),"#f7f7f5");d=ImageDraw.Draw(image);f=font(13);h=font(16)
    def clipped(s,limit,face=f):
        # Bound character count and show explicit ellipsis rather than overflow.
        s=str(s).replace("\n"," ").replace("\r"," ").replace("\t"," ")[:256]
        if face.getlength(s)<=limit:return s
        while s and face.getlength(s+"…")>limit:s=s[:-1]
        return s+"…"
    d.text((10,8),clipped(page["title"],300,h),font=h,fill="#102321")
    d.rectangle((8,33,312,56),fill="#d8e9e1")
    cols=len(page["columns"]);cw=90
    for c,col in enumerate(page["columns"]):d.text((37+c*cw,37),col,font=f,fill="#31564a")
    for i,row in enumerate(page["values"]):
        y=57+i*24
        if i%2==0:d.rectangle((8,y,312,y+23),fill="#edf1ec")
        d.text((10,y+3),str(page["row"]+i),font=f,fill="#66756f")
        for j,val in enumerate(row):
            d.text((37+j*cw,y+3),clipped(val,cw-8),font=f,fill="#182420")
            d.line((32+j*cw,y,32+j*cw,y+24),fill="#d4ddd6")
        d.line((8,y+23,312,y+23),fill="#d4ddd6")
    return image

@dataclass
class Record:
    epoch:int; task:int; attachment:int; name:str; kind:str; source:Path; hash:str; rendered:Path; pages:int; text:list|None

class PreviewStore:
    def __init__(self,epoch):
        if type(epoch)is not int or epoch<=0:raise PreviewError("bad_epoch")
        self.epoch=epoch;self.tmp=tempfile.TemporaryDirectory(prefix="rios-doc-");self.root=Path(self.tmp.name).resolve();self.rows=OrderedDict()
    def close(self):self.tmp.cleanup()
    def register(self,epoch,task,attachment,fd,name,*,deduplicate=False):
        # Ownership of fd transfers to this method, even on validation error.
        with os.fdopen(fd,"rb") as fp:
            if epoch!=self.epoch:raise PreviewError("session_mismatch",409)
            if type(task)is not int or type(attachment)is not int or not 0<task<=0xffffffff or not 0<attachment<=0xffffffff:raise PreviewError("invalid_id")
            check_name(name);k=kind(name)
            if k=="unsupported":raise PreviewError("unsupported_format",415)
            if (task,attachment) in self.rows:raise PreviewError("record_conflict",409)
            st=os.fstat(fp.fileno())
            if not stat.S_ISREG(st.st_mode) or not 0<st.st_size<=MAX_SOURCE:raise PreviewError("invalid_source")
            folder=self.root/secrets.token_hex(10);folder.mkdir(mode=0o700)
            src=folder/("source"+Path(name).suffix.lower());digest=hashlib.sha256();n=0
            try:
                with src.open("xb") as out:
                    while data:=fp.read(65536):
                        n+=len(data)
                        if n>MAX_SOURCE:raise PreviewError("source_limit",413)
                        digest.update(data);out.write(data)
                if n!=st.st_size:raise PreviewError("source_changed",409)
                # Resource requests may reuse an immutable matching preview only
                # after rereading and hashing the currently authorized source.
                if deduplicate:
                    same=next((r for r in self.rows.values() if r.kind==k and r.name==name and r.hash==digest.hexdigest()),None)
                    if same:
                        shutil.rmtree(folder)
                        return self.manifest(epoch,same.task,same.attachment)
                rendered=src;txt=None
                if k in ("word","slides"):rendered=office_to_pdf(src,folder)
                if k in ("pdf","word","slides"):pages=pdf_count(rendered)
                elif k=="sheet":txt=sheet_pages(src);pages=len(txt)
                elif k in ("text","code"):txt=text_pages(src);pages=len(txt)
                else:
                    try:
                        with Image.open(src) as im:
                            if im.width*im.height>MAX_IMAGE_PIXELS or getattr(im,"n_frames",1)!=1:raise PreviewError("image_limit",413)
                            im.verify()
                    except (OSError,Image.DecompressionBombError):raise PreviewError("invalid_image",422) from None
                    pages=1
                r=Record(epoch,task,attachment,name,k,src,digest.hexdigest(),rendered,pages,txt)
                while len(self.rows)>=8:
                    _,old=self.rows.popitem(last=False)
                    shutil.rmtree(old.source.parent)
                self.rows[(task,attachment)]=r
                return self.manifest(epoch,task,attachment)
            except Exception:
                shutil.rmtree(folder,ignore_errors=True);raise
    def _record(self,epoch,task,aid):
        if epoch!=self.epoch:raise PreviewError("session_mismatch",409)
        r=self.rows.get((task,aid))
        if not r:raise PreviewError("attachment_not_found",404)
        self.rows.move_to_end((task,aid))
        return r
    def manifest(self,epoch,task,aid):
        r=self._record(epoch,task,aid)
        return {"session_epoch":epoch,"task_id":task,"attachment_id":aid,"name":r.name,"kind":r.kind,"icon":ICONS[r.kind],"sha256":r.hash,"pages":r.pages,"sizes":list(SIZES),"zoom":[1,2,3],"formats":["png","rgb565"],"max_viewport_px":466,"view_mode":"table" if r.kind=="sheet" else "reflow" if r.kind in ("text","code") else "page"}
    def summary(self,epoch,task,aid,max_chars=240):
        r=self._record(epoch,task,aid)
        raw_text=""
        if r.kind in ("text","code") and r.text:
            # Summary extracts the immutable source text rather than joining
            # visual wrap lines, which would corrupt checksums and identifiers.
            raw_text=r.source.read_text(encoding="utf-8-sig")
        elif r.kind=="sheet" and r.text:
            # A sheet page is a structured table, not a list of text lines.
            # Extract actual cell values/formula strings with row/column labels,
            # never the internal dictionary keys or calculated guesses.
            first=r.text[0]
            tokens=[first["title"]]
            for row,values in enumerate(first["values"],first["row"]):
                for col,value in zip(first["columns"],values):
                    if value:tokens.append(f"{col}{row}: {value}")
            raw_text=" | ".join(tokens)
        elif r.kind in ("pdf","word","slides") and r.pages>0:
            with fitz.open(r.rendered) as doc:
                raw_text=doc[0].get_text("text") or ""
        cleaned=" ".join(re.sub(r"[\x00-\x1f\x7f-\x9f]+"," ",raw_text).split())
        snippet=cleaned[:max_chars]
        return {"ok":True,"session_epoch":epoch,"task_id":task,"attachment_id":aid,"name":r.name,"kind":r.kind,"pages":r.pages,"sha256":r.hash,"snippet":snippet,"handoff_recommended":r.pages>1 or r.kind in ("pdf","word","slides","sheet")}
    def render(self,epoch,task,aid,page=0,zoom=1,x=0,y=0,size=320,format="rgb565"):
        r=self._record(epoch,task,aid)
        if any(type(v)is not int for v in (page,zoom,x,y,size)) or not 0<=page<r.pages or zoom not in (1,2,3) or not 0<=x<zoom or not 0<=y<zoom or size not in SIZES or format not in ("png","rgb565"):
            raise PreviewError("invalid_viewport")
        if r.kind in ("pdf","word","slides"):
            with fitz.open(r.rendered) as doc:
                p=doc[page];rect=p.rect
                if not 0<rect.width<=20000 or not 0<rect.height<=20000:raise PreviewError("page_dimensions")
                w,h=rect.width/zoom,rect.height/zoom
                clip=fitz.Rect(rect.x0+x*w,rect.y0+y*h,rect.x0+(x+1)*w,rect.y0+(y+1)*h)
                scale=min((size-4)/w,(size-4)/h)
                pix=p.get_pixmap(matrix=fitz.Matrix(scale,scale),clip=clip,alpha=False,colorspace=fitz.csRGB,annots=False)
                image=Image.frombytes("RGB",(pix.width,pix.height),pix.samples)
        elif r.kind=="sheet":
            image=sheet_image(r.text[page]);
            if zoom>1:image=image.crop((320*x//zoom,320*y//zoom,320*(x+1)//zoom,320*(y+1)//zoom))
        elif r.kind in ("text","code"):
            image=Image.new("RGB",(320,320),"#111318" if r.kind=="code" else "#f8f5ed");draw=ImageDraw.Draw(image);f=font(16,True)
            for i,line in enumerate(r.text[page]):draw.text((12,10+20*i),line,font=f,fill="#e4e7ee" if r.kind=="code" else "#202020")
            if zoom>1:image=image.crop((320*x//zoom,320*y//zoom,320*(x+1)//zoom,320*(y+1)//zoom))
        else:
            from PIL import ImageOps
            with Image.open(r.rendered) as im:
                img=ImageOps.exif_transpose(im).convert("RGBA");w,h=img.size
                image=img.crop((w*x//zoom,h*y//zoom,w*(x+1)//zoom,h*(y+1)//zoom))
        from PIL import ImageOps
        image=ImageOps.contain(image,(size-4,size-4),Image.Resampling.LANCZOS)
        canvas=Image.new("RGB",(size,size),"#101218")
        if image.mode=="RGBA":canvas.paste(image,((size-image.width)//2,(size-image.height)//2),image)
        else:canvas.paste(image,((size-image.width)//2,(size-image.height)//2))
        if format=="png":
            dest=io.BytesIO();canvas.save(dest,format="PNG");raw=dest.getvalue();mime="image/png"
        else:
            import struct
            data=canvas.get_flattened_data() if hasattr(canvas,"get_flattened_data") else canvas.getdata()
            raw=b"".join(struct.pack("<H",((a>>3)<<11)|((b>>2)<<5)|(c>>3)) for a,b,c in data);mime="application/octet-stream"
        return raw,{"Content-Type":mime,"Content-Length":str(len(raw)),"X-Width":str(size),"X-Height":str(size),"X-SHA256":hashlib.sha256(raw).hexdigest(),"X-RIO-Session":str(epoch),"X-Task-ID":str(task),"X-Attachment-ID":str(aid),"X-Page":str(page),"X-Pages":str(r.pages),"X-Zoom":str(zoom),"X-Tile-X":str(x),"X-Tile-Y":str(y),"Cache-Control":"no-store"}


class ResourceOpenCache:
    """Eight rendered resources in RAM/disk; small opaque request ledger
    in the temporary preview scope prevents stale request IDs from reopening
    changed content or addressing a recycled preview. Caller holds route lock."""
    def __init__(self,explorer,store):
        self.explorer=explorer;self.store=store;self.next=1
        self.path=store.root/"open-replay.sqlite"
        with closing(sqlite3.connect(self.path)) as db:
            db.execute("CREATE TABLE opens (request_id TEXT PRIMARY KEY, node TEXT NOT NULL, preview_id INTEGER NOT NULL)")
            db.commit()

    def open(self,data):
        if not isinstance(data,dict) or set(data)!={"node_id","request_id"} or not isinstance(data["request_id"],str) or not re.fullmatch(r"[A-Za-z0-9_.-]{1,80}",data["request_id"]):
            raise PreviewError("bad_open")
        rid=data["request_id"];node=data["node_id"]
        if not isinstance(node,str) or not re.fullmatch("[a-f0-9]{32}",node):raise PreviewError("bad_open")
        with closing(sqlite3.connect(self.path)) as db:
            prior=db.execute("SELECT node,preview_id FROM opens WHERE request_id=?",(rid,)).fetchone()
            if prior:
                if prior[0]!=node:raise PreviewError("request_conflict",409)
                key=(prior[1],prior[1])
                if key not in self.store.rows:raise PreviewError("replay_expired",409)
                return self.store.manifest(self.store.epoch,*key)
            fd,name=self.explorer.open(self.store.epoch,node)
            ident=self.next;self.next+=1
            m=self.store.register(self.store.epoch,ident,ident,fd,name,deduplicate=True)
            db.execute("INSERT INTO opens VALUES (?,?,?)",(rid,node,m["task_id"]))
            db.commit()
            return m
