import hashlib,io,os,shutil,tempfile,unittest
from pathlib import Path
from PIL import Image,ImageDraw
import fitz
from preview import Explorer,PreviewStore,PreviewError,ResourceOpenCache,office_to_pdf

def fixtures(root):
    from docx import Document
    from pptx import Presentation
    from pptx.util import Inches
    from openpyxl import Workbook
    p=fitz.open()
    for i in range(2):
        page=p.new_page(width=595,height=842);page.insert_text((70,90),f"PDF page {i+1}",fontsize=32);page.draw_rect(fitz.Rect(60,140,510,360),fill=(0.1,0.5,0.8))
    p.save(root/"report.pdf");p.close()
    d=Document();d.add_heading("Word preview fixture",0);d.add_paragraph("A real Office document rendering sample.");d.add_page_break();d.add_paragraph("Second page.");d.save(root/"report.docx")
    prs=Presentation()
    for i in range(2):
        slide=prs.slides.add_slide(prs.slide_layouts[5]);slide.shapes.title.text=f"Slide {i+1}"
        box=slide.shapes.add_textbox(Inches(1),Inches(2),Inches(5),Inches(1));box.text="Presentation viewport"
    prs.save(root/"slides.pptx")
    wb=Workbook();ws=wb.active;ws.title="Measurements";ws.append(["Item","Value","Unit"])
    for i in range(12):ws.append([f"Sample {i+1}",i*3,"V"])
    wb.save(root/"measure.xlsx")
    (root/"code.py").write_text("\n".join(f'print("line {i}: 测试")' for i in range(31)),encoding="utf-8")
    (root/"notes.txt").write_text("中文预览\nFile browsing fixture",encoding="utf-8")
    image=Image.new("RGB",(640,480),"#efd4a0");draw=ImageDraw.Draw(image);draw.rectangle((40,40,280,300),fill="#ae482e");image.save(root/"picture.png")
    (root/"folder").mkdir();(root/"folder"/"nested.txt").write_text("nested file")

class Acceptance(unittest.TestCase):
    def test_real_multiformat_and_boundaries(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)/"authorized";root.mkdir();fixtures(root)
            (Path(tmp)/"outside.txt").write_text("private")
            (root/"link.txt").symlink_to(Path(tmp)/"outside.txt")
            e=Explorer(root,9182);store=PreviewStore(9182)
            try:
                page1=e.list(9182,e.root_id,0,4);page2=e.list(9182,e.root_id,1,4)
                self.assertEqual(page1["pages"],2);self.assertEqual(page1["total"],8)
                rows={a["name"]:a for a in page1["entries"]+page2["entries"]}
                self.assertNotIn("link.txt",rows)
                folder=e.list(9182,rows["folder"]["id"]);self.assertEqual(folder["entries"][0]["name"],"nested.txt")
                self.assertEqual(folder["parent_id"],e.root_id)
                with self.assertRaises(PreviewError):e.list(9183,e.root_id)
                with self.assertRaises(PreviewError):e.open(9182,"../outside.txt")
                output=Path(__file__).parent/"test-output";output.mkdir(exist_ok=True)
                for id,name in enumerate(("report.pdf","report.docx","slides.pptx","measure.xlsx","code.py","notes.txt","picture.png"),1):
                    fd,filename=e.open(9182,rows[name]["id"]);m=store.register(9182,id,id,fd,filename)
                    self.assertGreaterEqual(m["pages"],1)
                    raw,h=store.render(9182,id,id,size=320,format="png")
                    with Image.open(io.BytesIO(raw)) as im:
                        self.assertEqual(im.size,(320,320))
                        self.assertGreater(len(im.getcolors(100000) or []),2)
                    (output/(name+".png")).write_bytes(raw)
                    zoom_png,_=store.render(9182,id,id,page=0,zoom=2,x=0,y=0,size=320,format="png");(output/(name+".zoom-2.png")).write_bytes(zoom_png)
                    raw2,h2=store.render(9182,id,id,page=0,zoom=2,x=0,y=0,size=160,format="rgb565")
                    self.assertEqual(len(raw2),51200);self.assertEqual(h2["X-SHA256"],hashlib.sha256(raw2).hexdigest())
                    if m["pages"]>1:
                        next_raw,_=store.render(9182,id,id,page=1,size=320,format="png");self.assertNotEqual(raw,next_raw);(output/(name+".page-2.png")).write_bytes(next_raw)
                    with self.assertRaises(PreviewError):store.render(9182,id+50,id)
                    with self.assertRaises(PreviewError):store.render(9183,id,id)
                    with self.assertRaises(PreviewError):store.render(9182,id,id,zoom=2,x=2)
                    print(f"{name}: {m['kind']}, {m['pages']} pages, png={len(raw)}, RGB565={len(raw2)}",flush=True)
                # Explicit replacement race: listing ID then symlink swap never opens outside.
                (root/"notes.txt").unlink();(root/"notes.txt").symlink_to(Path(tmp)/"outside.txt")
                with self.assertRaises(PreviewError):e.open(9182,rows["notes.txt"]["id"])
            finally:store.close()
class LifecycleTests(unittest.TestCase):
    def test_replaced_authorized_root_does_not_open_old_nodes(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent=Path(tmp);approved=parent/"approved";approved.mkdir()
            (approved/"notes.txt").write_text("approved fixture",encoding="utf-8")
            separate=parent/"separate";separate.mkdir()
            (separate/"notes.txt").write_text("separate fixture",encoding="utf-8")
            explorer=Explorer(approved,123)
            try:
                node=explorer.list(123,explorer.root_id)["entries"][0]["id"]
                approved.rename(parent/"retired");separate.rename(approved)
                with self.assertRaises(PreviewError) as listing:
                    explorer.list(123,explorer.root_id)
                self.assertEqual(listing.exception.code,"source_unavailable")
                with self.assertRaises(PreviewError) as opening:
                    fd,_=explorer.open(123,node);os.close(fd)
                self.assertEqual(opening.exception.code,"source_unavailable")
            finally:explorer.close()
            explorer.close() # idempotent cleanup of the retained root descriptor

    def test_gateway_disabled_explorer_revokes_cached_resource_access(self):
        import json,secrets,threading,time
        from http.client import HTTPConnection
        from gateway.rio_gateway import serve
        from services.document_preview.gateway_routes import install
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);approved=root/"authorized";approved.mkdir()
            (approved/"notes.txt").write_text("owner-approved fixture",encoding="utf-8")
            token=secrets.token_urlsafe(32)
            server=serve(root/"gateway",token,port=0,step_delay=.01)
            routes=install(server,approved);worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
            def req(path,body=None):
                conn=HTTPConnection("127.0.0.1",server.server_port,timeout=4)
                headers={"Authorization":"Bearer "+token,"X-RIO-Session":str(server.gateway.epoch),"Content-Type":"application/json"}
                try:
                    conn.request("GET" if body is None else "POST",path,None if body is None else json.dumps(body),headers)
                    r=conn.getresponse();return r.status,json.loads(r.read())
                finally:conn.close()
            try:
                code,root_info=req("/v1/documents/root");self.assertEqual(code,200)
                code,listing=req("/v1/documents/directory/"+root_info["root_id"]);self.assertEqual(code,200)
                code,m=req("/v1/documents/open",{"request_id":"open-before-revoke","node_id":listing["entries"][0]["id"]});self.assertEqual(code,200)
                url=f"/v1/documents/resource/{m['task_id']}/{m['attachment_id']}/summary"
                code,summary=req(url);self.assertEqual(code,200);self.assertIn("owner-approved fixture",summary["snippet"])
                with routes.lock:routes.explorer=None
                code,_=req("/v1/documents/root");self.assertEqual(code,503)
                for target in (url,url.replace("/summary","/manifest"),url.replace("/summary","/page")):
                    code,denied=req(target)
                    self.assertEqual((code,denied),(503,{"ok":False,"error":"explorer_not_configured"}))
                # Separate task attachments remain authorized by the task
                # lifecycle, even when resource browsing is disabled.
                (server.gateway.inbox/"source.txt").write_text("actual task fixture",encoding="utf-8")
                code,job=req("/v1/tasks",{"request_id":"hash-after-revoke","kind":"hash","name":"source.txt","steps":1})
                self.assertEqual(code,201);tid=job["task_id"];deadline=time.monotonic()+3
                while time.monotonic()<deadline and server.gateway.task_record(tid)["state"]!="completed":time.sleep(.02)
                self.assertEqual(server.gateway.task_record(tid)["state"],"completed")
                code,summary=req(f"/v1/documents/task/{tid}/{tid}/summary")
                self.assertEqual(code,200);self.assertIn(hashlib.sha256(b"actual task fixture").hexdigest(),summary["snippet"])
            finally:server.shutdown();server.server_close();worker.join()

    def test_open_past_old_capacity_and_fenced_replay(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            for i in range(12):(root/f"file-{i:02d}.txt").write_text(f"contents {i}",encoding="utf-8")
            explorer=Explorer(root,123);store=PreviewStore(123);opens=ResourceOpenCache(explorer,store)
            try:
                rows=explorer.list(123,explorer.root_id,0,12)["entries"]
                first=rows[0]["id"]
                m=opens.open({"request_id":"first","node_id":first})
                for i in range(12):
                    # Same content + name is one immutable preview even with new request IDs.
                    same=opens.open({"request_id":f"same-{i}","node_id":first})
                    self.assertEqual(same["task_id"],m["task_id"])
                self.assertEqual(len(store.rows),1)
                for i,row in enumerate(rows[1:]):
                    opens.open({"request_id":f"new-{i}","node_id":row["id"]})
                self.assertEqual(len(store.rows),8)
                with self.assertRaises(PreviewError) as ctx:opens.open({"request_id":"first","node_id":first})
                self.assertEqual(ctx.exception.code,"replay_expired")
                with self.assertRaises(PreviewError) as ctx:opens.open({"request_id":"first","node_id":rows[1]["id"]})
                self.assertEqual(ctx.exception.code,"request_conflict")
                # Reopening is a fresh explicit request; a changed file gets a new hash/ID.
                (root/"file-00.txt").write_text("changed",encoding="utf-8")
                reopened=opens.open({"request_id":"fresh","node_id":first})
                self.assertNotEqual(reopened["task_id"],m["task_id"])
                self.assertNotEqual(reopened["sha256"],m["sha256"])
                image,_=store.render(123,reopened["task_id"],reopened["attachment_id"],size=160)
                self.assertEqual(len(image),51200)
            finally:store.close()

    def test_converter_does_not_inherit_credentials(self):
        from unittest.mock import patch
        from docx import Document
        with tempfile.TemporaryDirectory() as tmp:
            work=Path(tmp);src=work/"test.docx";doc=Document();doc.add_paragraph("fixture");doc.save(src)
            captured={}
            class Fake:
                def __init__(self,cmd,**kw):
                    captured.update(kw["env"])
                    (work/"render"/"test.pdf").write_bytes(b"fixture PDF")
                def wait(self,timeout=None):return 0
            with patch.dict(os.environ,{"DEEPSEEK_API_KEY":"secret-fixture","RIO_GATEWAY_TOKEN":"secret-fixture","BRAVE_SEARCH_API_KEY":"secret-fixture","HTTP_PROXY":"secret-proxy","LD_PRELOAD":"secret-loader","CUSTOM_SECRET":"secret-other"}),patch("preview.shutil.which",return_value="/usr/bin/libreoffice"),patch("preview.subprocess.Popen",Fake):
                office_to_pdf(src,work)
            self.assertEqual(captured["HOME"],str(work))
            self.assertFalse(any("secret" in str(v) for v in captured.values()))
            self.assertEqual(set(captured),{"PATH","HOME","TMPDIR","TMP","TEMP","XDG_CONFIG_HOME","XDG_DATA_HOME","XDG_CACHE_HOME","LANG","LC_ALL"})

class VerifyOoxmlTests(unittest.TestCase):
    def test_verify_ooxml_hardening(self):
        import zipfile
        from preview import verify_ooxml
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            # 1. Root-level customUI/customUI.xml rejected
            z1=root/"customui.docx"
            with zipfile.ZipFile(z1,"w") as z:
                z.writestr("customUI/customUI.xml","<customUI/>")
            with self.assertRaises(PreviewError) as c1: verify_ooxml(z1)
            self.assertEqual(c1.exception.code,"active_document")
            # 2. UTF-16 .rels with TargetMode="External" rejected
            z2=root/"utf16.docx"
            rels='<?xml version="1.0" encoding="utf-16"?><Relationships><Relationship Id="r1" Target="https://evil.invalid" TargetMode="External"/></Relationships>'
            with zipfile.ZipFile(z2,"w") as z:
                z.writestr("_rels/.rels",rels.encode("utf-16"))
            with self.assertRaises(PreviewError) as c2: verify_ooxml(z2)
            self.assertEqual(c2.exception.code,"external_relationship")
            # 3. XML entity encoded External rejected
            z3=root/"entity.docx"
            rels3='<?xml version="1.0"?><Relationships><Relationship Id="r1" Target="https://evil.invalid" TargetMode="&#69;xternal"/></Relationships>'
            with zipfile.ZipFile(z3,"w") as z:
                z.writestr("_rels/.rels",rels3)
            with self.assertRaises(PreviewError) as c3: verify_ooxml(z3)
            self.assertEqual(c3.exception.code,"external_relationship")
            # 4. Valid internal .rels passes
            z4=root/"ok.docx"
            rels4='<?xml version="1.0"?><Relationships><Relationship Id="r1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/></Relationships>'
            with zipfile.ZipFile(z4,"w") as z:
                z.writestr("_rels/.rels",rels4)
            verify_ooxml(z4)

class DocumentSummaryTests(unittest.TestCase):
    def test_sheet_summary_contains_real_cell_values_not_internal_keys(self):
        from openpyxl import Workbook
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);sheet=root/"measurements.xlsx"
            wb=Workbook();ws=wb.active;ws.title="Meter data"
            ws.append(["Voltage","Current"]);ws.append([12.5,0.42]);ws.append(["=A2*B2","Watts"])
            wb.save(sheet);wb.close()
            store=PreviewStore(123)
            try:
                store.register(123,1,1,os.open(sheet,os.O_RDONLY),sheet.name)
                summary=store.summary(123,1,1)
                snippet=summary["snippet"]
                self.assertIn("Meter data",snippet)
                self.assertIn("Voltage",snippet);self.assertIn("12.5",snippet)
                self.assertIn("0.42",snippet);self.assertIn("=A2*B2",snippet)
                self.assertNotEqual(snippet,"title row columns values")
                self.assertTrue(summary["handoff_recommended"])
                self.assertLessEqual(len(snippet),240)
            finally:store.close()

    def test_document_summary_text_and_pdf(self):
        import fitz
        from preview import PreviewStore
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            store=PreviewStore(123)
            try:
                txt=root/"note.txt";txt.write_text("First line summary\nSecond line detail",encoding="utf-8")
                store.register(123,1,1,os.open(txt,os.O_RDONLY),"note.txt")
                s1=store.summary(123,1,1)
                self.assertEqual(s1["name"],"note.txt")
                self.assertIn("First line summary",s1["snippet"])
                self.assertFalse(s1["handoff_recommended"])

                pdf=root/"multi.pdf";doc=fitz.open()
                for i in range(2):
                    page=doc.new_page();page.insert_text((72,72),f"Page {i+1} report content")
                doc.save(pdf);doc.close()
                store.register(123,2,2,os.open(pdf,os.O_RDONLY),"multi.pdf")
                s2=store.summary(123,2,2)
                self.assertEqual(s2["pages"],2)
                self.assertIn("Page 1 report content",s2["snippet"])
                self.assertTrue(s2["handoff_recommended"])
                with self.assertRaises(PreviewError) as ctx:
                    store.summary(999,2,2)
                self.assertEqual(ctx.exception.status,409)
            finally:
                store.close()

if __name__=="__main__":unittest.main(verbosity=2)
