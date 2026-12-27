"""Revision-guarded owner memory, using actual SQLite and localhost HTTP."""
import contextlib
import io
import json
import os
import secrets
import sqlite3
import tempfile
import threading
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest.mock import patch
from urllib import request, error

from gateway.rio_gateway import APIError, serve
from gateway.personal_memory import Memory
from gateway import personal_cli
from gateway.agent_v2 import client as agent_cli
from gateway.agent_v2.api import install


class MemoryCAS(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.root=Path(self.tmp.name)
        self.a=Memory(self.root)
        self.b=Memory(self.root)
        self.addCleanup(self.tmp.cleanup)

    def conflict(self,fn,*args,**kwargs):
        with self.assertRaises(APIError) as c:fn(*args,**kwargs)
        self.assertEqual((c.exception.status,c.exception.code),(409,"memory_revision_conflict"))

    def test_exact_change_delete_and_same_name_aba(self):
        self.a.put("n","Synthetic first","note",expected_revision=None)
        first=self.a.get("n")
        self.a.put("n",first["text"],first["kind"],expected_revision=first["revision"])
        self.assertEqual(first,self.b.get("n")) # true no-op
        self.conflict(self.b.put,"n","Duplicate",expected_revision=None)
        self.b.put("n","Synthetic second","project",expected_revision=first["revision"])
        second=self.a.get("n");self.assertNotEqual(first["revision"],second["revision"])
        self.conflict(self.a.put,"n","Stale update",expected_revision=first["revision"])
        self.conflict(self.a.remove,"n",expected_revision=first["revision"])
        self.assertEqual(self.a.get("n"),second)
        self.b.remove("n",expected_revision=second["revision"])
        self.a.put("n",first["text"],first["kind"],expected_revision=None)
        self.assertNotEqual(self.a.get("n")["revision"],first["revision"])
        self.conflict(self.b.remove,"n",expected_revision=first["revision"])
        self.assertEqual(self.b.get("n")["text"],first["text"])
        self.a.remove("n",expected_revision=self.a.get("n")["revision"])
        self.conflict(self.b.remove,"n",expected_revision=second["revision"])

    def test_concurrent_two_connections(self):
        self.a.put("n","Base",expected_revision=None)
        rev=self.a.get("n")["revision"]
        barrier=threading.Barrier(2)
        def attempt(memory,value):
            barrier.wait(timeout=2)
            try:
                memory.put("n",value,expected_revision=rev)
                return value
            except APIError as e:
                self.assertEqual((e.status,e.code),(409,"memory_revision_conflict"))
                return None
        with ThreadPoolExecutor(max_workers=2) as ex:
            x=ex.submit(attempt,self.a,"Concurrent A")
            y=ex.submit(attempt,self.b,"Concurrent B")
            winners=[v for v in (x.result(timeout=5),y.result(timeout=5)) if v]
        self.assertEqual(len(winners),1)
        self.assertEqual(self.a.get("n")["text"],winners[0])
        # Concurrent delete versus update has exactly one winner as well.
        rev=self.a.get("n")["revision"];barrier=threading.Barrier(2)
        def remove():
            barrier.wait(timeout=2)
            try:self.a.remove("n",expected_revision=rev);return "delete"
            except APIError as e:
                self.assertEqual((e.status,e.code),(409,"memory_revision_conflict"));return None
        with ThreadPoolExecutor(max_workers=2) as ex:
            x=ex.submit(remove);y=ex.submit(attempt,self.b,"Concurrent replacement")
            winner=[v for v in (x.result(timeout=5),y.result(timeout=5)) if v]
        self.assertEqual(len(winner),1)
        if winner[0]=="delete":self.assertIsNone(self.a.get("n"))
        else:self.assertEqual(self.a.get("n")["text"],winner[0])

    def test_legacy_empty_revision_migration_concurrent_open(self):
        with self.a.connection() as c:
            c.execute("INSERT INTO memory VALUES('old1','Legacy note 1',1,'note','')")
            c.execute("INSERT INTO memory VALUES('old2','Legacy note 2',2,'project','')")
        barrier=threading.Barrier(2)
        def migrate():
            barrier.wait(timeout=2);return Memory(self.root).records()
        with ThreadPoolExecutor(max_workers=2) as ex:
            a=ex.submit(migrate);b=ex.submit(migrate)
            rows=a.result(timeout=5)
            self.assertEqual(rows,b.result(timeout=5))
        self.assertEqual(rows,Memory(self.root).records())
        self.assertEqual([r["updated"] for r in rows],[1,2])
        self.assertEqual([r["text"] for r in rows],["Legacy note 1","Legacy note 2"])
        self.assertNotEqual(rows[0]["revision"],rows[1]["revision"])
        self.assertTrue(all(len(r["revision"])==24 for r in rows))
        self.a.put("old1","Edited",expected_revision=rows[0]["revision"])
        self.a.remove("old2",expected_revision=rows[1]["revision"])
        # Old clients retain behavior with no expected_revision.
        self.a.put("old1","Legacy unconditional")
        self.b.remove("old1");self.assertIsNone(self.b.get("old1"))

    def test_malformed_revision_never_mutates(self):
        self.a.put("n","Synthetic retained")
        old=self.a.get("n")
        for revision in ("",42,True,"z"*24,"a"*23,{},None):
            with self.assertRaises(APIError) as c:self.a.remove("n",expected_revision=revision)
            self.assertEqual((c.exception.status,c.exception.code),(400,"bad_memory_revision"))
            self.assertEqual(old,self.a.get("n"))
        for revision in (True,0,"","x"*24):
            with self.assertRaises(APIError) as c:self.a.put("n","Invalid",expected_revision=revision)
            self.assertEqual((c.exception.status,c.exception.code),(400,"bad_memory_revision"))
            self.assertEqual(old,self.a.get("n"))


class MemoryCASHTTP(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.token=secrets.token_urlsafe(32)
        self.server=serve(Path(self.tmp.name)/"work",self.token,port=0)
        install(self.server,search_key="")
        self.thread=threading.Thread(target=self.server.serve_forever,daemon=True);self.thread.start()
        self.url=f"http://127.0.0.1:{self.server.server_address[1]}"
        self.epoch=self.server.gateway.epoch
        self.addCleanup(self.close)

    def close(self):
        self.server.shutdown();self.thread.join(timeout=3);self.server.server_close();self.tmp.cleanup()

    def post(self,path,body,expected=200,**headers):
        h={"Authorization":"Bearer "+self.token,"X-RIO-Session":str(self.epoch),
           "Content-Type":"application/json",**headers}
        prefix="/v1/personal/" if path.startswith("context/") else "/v1/personal/memory/"
        q=request.Request(self.url+(path if path.startswith("/") else prefix+path),json.dumps(body).encode(),h)
        opener=request.build_opener(request.ProxyHandler({}))
        try:
            with opener.open(q,timeout=5) as r:status=r.status;value=json.load(r)
        except error.HTTPError as e:status=e.code;value=json.load(e)
        self.assertEqual(status,expected,value);return value

    def put(self,text,revision,**more):
        return self.post("put",{"id":"n","kind":"note","text":text,
                  "confirm":True,"expected_revision":revision,**more})

    def record(self):
        return self.post("get",{"id":"n"})["record"]

    def test_http_cas_and_authority(self):
        self.assertIsNone(self.record())
        self.put("Synthetic first",None)
        first=self.record()
        self.put("Synthetic replacement",first["revision"])
        second=self.record()
        stale={"id":"n","confirm":True,"expected_revision":first["revision"]}
        self.assertEqual(self.post("delete",stale,409)["error"],"memory_revision_conflict")
        self.assertEqual(self.post("put",{**stale,"text":"Stale","kind":"note"},409)["error"],"memory_revision_conflict")
        self.post("delete",{**stale,"expected_revision":None},400)
        self.post("delete",{**stale,"expected_revision":second["revision"],"confirm":False},403)
        self.post("delete",{**stale,"expected_revision":second["revision"]},401,Authorization="Bearer wrong")
        self.post("delete",{**stale,"expected_revision":second["revision"]},409,**{"X-RIO-Session":"0"})
        self.post("delete",{**stale,"expected_revision":second["revision"]},403,Origin="https://other.example")
        self.assertEqual(self.record(),second)
        self.post("delete",{**stale,"expected_revision":second["revision"]})
        self.assertIsNone(self.record())
        self.put("Synthetic first",None)
        self.post("delete",stale,409)
        self.assertNotEqual(self.record()["revision"],first["revision"])

    def test_both_http_routes_require_explicit_mutation_policy(self):
        for put,delete,extra,fields in (
            ("put","delete",{},{"kind":"note"}),
            ("/v2/agent/memory","/v2/agent/memory/delete",{"session_epoch":self.epoch},{}),
        ):
            self.assertIsNone(self.record())
            base={"id":"n","confirm":True,**extra}
            body={**base,**fields,"text":"Synthetic initial"}
            self.post(put,body,400)  # even create requires null expected revision
            self.post(put,{**body,"expected_revision":None})
            first=self.record()
            for path,data in ((put,{**body,"text":"Unexpected overwrite"}),(delete,base)):
                for policy in ({},{"unconditional":False},{"unconditional":1},
                               {"unconditional":"true"},{"unconditional":True,"expected_revision":first["revision"]}):
                    self.post(path,{**data,**policy},400)
                    self.assertEqual(self.record(),first)
                self.post(path,{**data,"unconditional":True,"confirm":False},403)
                self.assertEqual(self.record(),first)
            self.post(put,{**body,"text":"Explicit replacement","unconditional":True})
            second=self.record();self.assertNotEqual(first["revision"],second["revision"])
            self.post(put,{**body,"expected_revision":first["revision"]},409)
            self.post(delete,{**base,"expected_revision":first["revision"]},409)
            self.post(delete,{**base,"expected_revision":None},400)
            self.assertEqual(self.record(),second)
            self.post(delete,{**base,"unconditional":True})
            self.assertIsNone(self.record())

    def test_cross_route_stale_edit_cannot_overwrite_or_delete(self):
        self.put("First",None)
        c=agent_cli.Client(self.url,self.token)
        first=c.request("/v2/agent/memory")["notes"][0]
        self.assertEqual(first["revision"],self.record()["revision"])
        self.put("New",first["revision"])
        base={"session_epoch":self.epoch,"id":"n","confirm":True,"expected_revision":first["revision"]}
        self.post("/v2/agent/memory",{**base,"text":"Stale"},409)
        self.post("/v2/agent/memory/delete",base,409)
        self.assertEqual(self.record()["text"],"New")

    def test_agent_cli_review_cas(self):
        entry=agent_cli.main
        rc,_,_=self.cli(["memory-put","n","Initial"],entry=entry)
        self.assertEqual(rc,0);first=self.record()
        rc,shown,_=self.cli(["memory-put","n","Declined"],lambda _: "NO",entry=entry)
        self.assertEqual(rc,0);self.assertIn("Initial",shown);self.assertEqual(first,self.record())
        def changed(_):
            self.put("Concurrent change",first["revision"]);return "UPDATE"
        rc,_,err=self.cli(["memory-put","n","Stale"],changed,entry=entry)
        self.assertEqual(rc,1);self.assertIn("memory_revision_conflict",err)
        rev=self.record()["revision"]
        rc,_,_=self.cli(["memory-delete","n","--revision",rev],entry=entry)
        self.assertEqual(rc,0);self.assertIsNone(self.record())

    def test_recreated_note_invalidates_context_preview(self):
        class LocalFixture:
            model_provider="fixture"
            def choose_scoped(self,*a,**kw):
                raise AssertionError("A stale preview must never reach a model")
        self.server.gateway.planner.provider=LocalFixture()
        self.put("Synthetic selected",None)
        first=self.record()
        prompt={"message":"Use the exact selected note","ids":["n"]}
        preview=self.post("context/preview",prompt)
        self.post("delete",{"id":"n","confirm":True,"expected_revision":first["revision"]})
        self.put("Synthetic selected",None)
        new=self.record()
        self.assertNotEqual(new["revision"],first["revision"])
        reply=self.post("context/ask",{**prompt,"digest":preview["digest"],"request_id":"test-aba","confirm":True},409)
        self.assertEqual(reply["error"],"memory_changed_or_missing_consent")

    def cli(self,args,confirm=None,entry=personal_cli.main):
        stdout,stderr=io.StringIO(),io.StringIO()
        with patch.dict(os.environ,{"RIO_GATEWAY_TOKEN":self.token}),patch("sys.argv",["personal_cli","--url",self.url,*args]),contextlib.redirect_stdout(stdout),contextlib.redirect_stderr(stderr):
            if confirm is None:
                with patch("builtins.input",side_effect=AssertionError("unexpected prompt")):rc=entry()
            else:
                with patch("builtins.input",side_effect=confirm):rc=entry()
        return rc,stdout.getvalue(),stderr.getvalue()

    def test_cli_create_review_decline_and_stale_confirmation(self):
        rc,_,_=self.cli(["remember","n","note","Synthetic first"])
        self.assertEqual(rc,0);first=self.record()
        rc,shown,_=self.cli(["remember","n","note","Synthetic not stored"],lambda _: "NO")
        self.assertEqual(rc,0);self.assertIn("Synthetic first",shown);self.assertEqual(self.record(),first)
        def changed(_):
            self.put("Synthetic concurrent",first["revision"])
            return "UPDATE"
        rc,shown,err=self.cli(["remember","n","project","Synthetic stale"],changed)
        self.assertEqual(rc,1);self.assertIn("memory_revision_conflict",err)
        self.assertNotIn("Synthetic concurrent",err)
        second=self.record();self.assertEqual(second["text"],"Synthetic concurrent")
        def replaced(_):
            self.post("delete",{"id":"n","confirm":True,"expected_revision":second["revision"]})
            self.put("Synthetic concurrent",None)
            return "DELETE"
        rc,_,err=self.cli(["forget","n"],replaced)
        self.assertEqual(rc,1);self.assertIn("memory_revision_conflict",err)
        new=self.record();self.assertNotEqual(new["revision"],second["revision"])
        rc,_,_=self.cli(["forget","n","--revision",new["revision"]])
        self.assertEqual(rc,0);self.assertIsNone(self.record())


if __name__=="__main__":unittest.main()
