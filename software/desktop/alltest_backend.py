"""ALLTEST backend layer: actual localhost, isolated workspaces, no real provider/network relay.
Runs discovered test cases individually and records failures/skips without hiding them.
"""
import json, os, pathlib, sys, time, unittest, traceback, shutil
ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
# Never inherit a configured paid model or a live provider into this experiment.
for k in list(os.environ):
    if k.upper().endswith(("API_KEY","ACCESS_TOKEN","AUTH_TOKEN")) or k.startswith("RIO_PI_"):
        os.environ.pop(k,None)
os.environ["RIO_PI_ENABLE_LIVE"]="0"
node=ROOT.parent/"node"
if (node/"node.exe").is_file():os.environ["PATH"]=str(node)+os.pathsep+os.environ.get("PATH","")
out=pathlib.Path(sys.argv[1]);out.parent.mkdir(parents=True,exist_ok=True)
class Recorder(unittest.TextTestResult):
    def __init__(self,*a,**kw):super().__init__(*a,**kw);self.rows=[];self.starts={}
    def startTest(self,test):self.starts[test.id()]=time.monotonic();super().startTest(test)
    def row(self,test,status,detail=""):
        self.rows.append({"test":test.id(),"status":status,"details":detail[:600],"seconds":round(time.monotonic()-self.starts.get(test.id(),time.monotonic()),3)})
    def addSuccess(self,test):super().addSuccess(test);self.row(test,"pass")
    def addFailure(self,test,err):super().addFailure(test,err);self.row(test,"fail",self._exc_info_to_string(err,test))
    def addError(self,test,err):super().addError(test,err);self.row(test,"fail",self._exc_info_to_string(err,test))
    def addSkip(self,test,reason):super().addSkip(test,reason);self.row(test,"skipped",reason)
class LocalTLS(unittest.TestCase):
    def test_authenticated_tls_transport_same_epoch(self):
        from desktop.bridge_backend import Controller
        import tempfile,ssl,http.client
        with tempfile.TemporaryDirectory(prefix="rios-alltest-") as td:
            c=Controller(pathlib.Path(td)/"data")
            try:
                s=c.start("experiment",str(pathlib.Path(td)/"work"),"f"*64)
                port=c._start_tls("127.0.0.1")
                def request(token,context):
                    conn=http.client.HTTPSConnection("127.0.0.1",port,context=context,timeout=8)
                    try:
                        conn.request("GET","/v1/snapshot",headers={"Authorization":"Bearer "+token})
                        r=conn.getresponse();return r.status,r.read()
                    finally:conn.close()
                ctx=ssl.create_default_context(cafile=str(c.ca))
                status,body=request("f"*64,ctx);self.assertEqual(status,200);self.assertEqual(json.loads(body)["session_epoch"],s["epoch"])
                self.assertEqual(request("a"*64,ctx)[0],401)
                with self.assertRaises(ssl.SSLError):request("f"*64,ssl.create_default_context())
                c.stop_remote();self.assertTrue(c.status()["running"])
            finally:c.stop()
loader=unittest.TestLoader()
suite=unittest.TestSuite();extra=[]
for module in ("desktop.test_bridge_backend","gateway.test_pi_bridge","gateway.test_agent_parallel_models","gateway.test_async_limits"):
    try:
        __import__(module,fromlist=[""])
        suite.addTests(loader.loadTestsFromName(module))
    except ImportError as e:extra.append({"test":module,"status":"skipped","details":str(e)[:200]})
suite.addTests(loader.loadTestsFromTestCase(LocalTLS))
# The output directory is separate from the app's real workspace and user config.
with open(out.with_suffix(".log"),"w",encoding="utf-8") as log:
    result=unittest.TextTestRunner(stream=log,verbosity=2,resultclass=Recorder).run(suite)
rows=result.rows+extra
out.write_text(json.dumps({"rows":rows,"passed":sum(r["status"]=="pass" for r in rows),"failed":sum(r["status"]=="fail" for r in rows),"skipped":sum(r["status"]=="skipped" for r in rows)},indent=2),encoding="utf-8")
sys.exit(0 if result.wasSuccessful() else 1)
