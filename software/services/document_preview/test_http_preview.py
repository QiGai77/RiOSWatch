import json,tempfile,threading,unittest,urllib.request,urllib.error,hashlib
from pathlib import Path
from http_preview import serve
TOKEN="local-test-only-owner-token"
class HTTPPreview(unittest.TestCase):
    def test_real_explorer_to_preview(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);(root/"notes.txt").write_text("真实文本\nhello world",encoding="utf-8")
            s=serve(root,TOKEN,0);t=threading.Thread(target=s.serve_forever,daemon=True);t.start()
            base=f"http://127.0.0.1:{s.server_address[1]}"
            def req(path,body=None,token=TOKEN,epoch=None):
                headers={"Authorization":"Bearer "+token,"X-RIO-Session":str(s.session.epoch if epoch is None else epoch)}
                if body is not None:headers["Content-Type"]="application/json"
                r=urllib.request.Request(base+path,data=None if body is None else json.dumps(body).encode(),headers=headers)
                try:
                    with urllib.request.urlopen(r,timeout=3) as res:
                        raw=res.read()
                        return res.status,json.loads(raw) if res.headers["Content-Type"]=="application/json" else raw,res.headers
                except urllib.error.HTTPError as e:return e.code,json.loads(e.read()),e.headers
            try:
                self.assertEqual(req("/v1/explorer/session",token="bad")[0],401)
                _,session,_=req("/v1/explorer/session");rootid=session["root_id"]
                c,listing,_=req("/v1/explorer/"+rootid);self.assertEqual(c,200)
                node=listing["entries"][0]["id"]
                c,m,_=req("/v1/explorer/open",{"node_id":node,"request_id":"open1"});self.assertEqual(c,201)
                self.assertEqual(req("/v1/explorer/open",{"node_id":node,"request_id":"open1"})[1],m)
                self.assertEqual(req("/v1/explorer/open",{"node_id":"a"*32,"request_id":"open1"})[0],409)
                url=f"/v1/tasks/{m['task_id']}/attachments/{m['attachment_id']}/document"
                c,data,h=req(url+"?page=0&size=160&format=rgb565");self.assertEqual(c,200);self.assertEqual(len(data),51200)
                self.assertEqual(h["X-SHA256"],hashlib.sha256(data).hexdigest())
                self.assertEqual(req(url+"?page=0&size=160&format=rgb565",epoch=0)[0],409)
                self.assertEqual(req(f"/v1/tasks/99/attachments/{m['attachment_id']}/document")[0],404)
                self.assertEqual(req(url+"?size=999999")[0],400)
                self.assertEqual(req(url+"?page=0&page=1")[0],400)
            finally:
                s.shutdown();s.server_close();t.join();s.session.store.close()
if __name__=="__main__":unittest.main(verbosity=2)
