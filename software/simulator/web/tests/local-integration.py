"""Real localhost HTTP test against actual owner-authorized gateway and companion fixture."""
import pathlib,sys, tempfile,threading,subprocess,http.client,json,time,socket,hashlib,os
from PIL import Image
ROOT=pathlib.Path(__file__).resolve().parents[1];WORKSPACE=ROOT.parent.parent
sys.path.insert(0,str(WORKSPACE/'gateway'))
from rio_gateway import serve
sys.path.insert(0,str(WORKSPACE/'companion/connect'))
from test_bridge import TestBridge
TOKEN='local-test-only-gateway-credential-12345'
def req(port,path,body=None,token=None,headers=None,expect_bytes=False):
 h=dict(headers or {});h.update({'Content-Type':'application/json'} if body is not None else {});h.update({'Authorization':'Bearer '+token} if token else {});c=http.client.HTTPConnection('127.0.0.1',port,timeout=10);c.request('POST' if body is not None else 'GET',path,json.dumps(body) if body is not None else None,h);r=c.getresponse();data=r.read();out=(r.status,data if expect_bytes else json.loads(data),dict(r.getheaders()));c.close();return out
def get_port():
 s=socket.socket();s.bind(('127.0.0.1',0));p=s.getsockname()[1];s.close();return p
with tempfile.TemporaryDirectory() as td:
 g=serve(td,TOKEN,port=0,step_delay=.01);gt=threading.Thread(target=g.serve_forever,daemon=True);gt.start();gp=g.server_port
 b=TestBridge('test_terminal_actual_approval_and_replay');b.setUp();cp=b.s.server_port;lp=get_port();node=None
 try:
  # True generated file and staged PNG imports; no personal input.
  Image.new('RGB',(16,12),(37,145,215)).save(pathlib.Path(td)/'inbox'/'sample.png')
  j1=req(gp,'/v1/tasks',{'request_id':'file-1','kind':'generate','name':'proof.txt','steps':2},TOKEN,{'X-RIO-Session':str(g.gateway.epoch)})[1]['task_id']
  j2=req(gp,'/v1/tasks',{'request_id':'image-1','kind':'image','name':'sample.png'},TOKEN,{'X-RIO-Session':str(g.gateway.epoch)})[1]['task_id']
  for _ in range(100):
   ss=req(gp,'/v1/snapshot',token=TOKEN)[1]
   if len([t for t in ss['tasks'] if t['id'] in (j1,j2) and t['state']=='completed'])==2:break
   time.sleep(.05)
  else:raise AssertionError(ss)
  # Actual approved subprocess in intentionally authorized Companion fixture session.
  j=b.propose('terminal.run',{'argv':[sys.executable,'-c','print("RiOS read-only viewer actual stdout")'],'cwd':'samples','timeout':5});job=b.runjob(j);assert job['state']=='succeeded'
  node=subprocess.Popen(['node','local-dev.mjs','--port',str(lp),'--gateway-port',str(gp),'--companion-port',str(cp)],cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
  for _ in range(100):
   try:
    if req(lp,'/local/capabilities',headers={'X-Rio-Local':'1'})[0]==200:break
   except OSError:time.sleep(.05)
  else:raise AssertionError('viewer did not start')
  H={'X-Rio-Local':'1'}
  assert req(lp,'/local/capabilities')[0]==403
  assert req(lp,'/local/capabilities',headers={**H,'Host':'evil.invalid'})[0]==403
  assert req(lp,'/local/capabilities',headers={**H,'Origin':'https://evil.invalid'})[0]==403
  assert req(lp,'/local/connect',{'source':'gateway','token':'wrong-credential-xxxxxxxxxxxxxxxxxx'},headers=H)[0]==401
  code,p,_=req(lp,'/local/connect',{'source':'gateway','token':TOKEN},headers=H);assert code==200 and TOKEN not in json.dumps(p);v=p['viewer'];assert v!=TOKEN
  code,s,_=req(lp,'/local/snapshot',token=v,headers=H);assert code==200 and s['source']=='gateway';assert len(s['tasks'])==2
  assert req(lp,'/local/snapshot',{'command':'whoami'},v,H)[0]==405
  assert req(lp,'/local/jobs/anything/execute',{},v,H)[0]==405
  for a in s['attachments']:
   code,data,hs=req(lp,f"/local/attachment/{a['task_id']}/{a['id']}",token=v,headers=H,expect_bytes=True);assert code==200;assert hashlib.sha256(data).hexdigest()==a['sha256']==hs['X-SHA256'];assert len(data)==a['size']
  assert any(a['is_image'] for a in s['attachments']) and any(not a['is_image'] for a in s['attachments'])
  c,p,_=req(lp,'/local/connect',{'source':'companion','token':b.auth},headers=H);assert c==200 and b.auth not in json.dumps(p);cv=p['viewer'];s=req(lp,'/local/snapshot',token=cv,headers=H)[1];assert s['jobs'][0]['stdout'].strip()=='RiOS read-only viewer actual stdout'
  assert req(lp,'/local/job-image/000000000000',token=cv,headers=H)[0]==404
  assert req(lp,'/local/disconnect',{},v,H)[0]==200;assert req(lp,'/local/snapshot',token=v,headers=H)[0]==401
  # Browser-facing public worker still has no local proxy. The normal code is not configured by this test.
  print('PASS actual gateway local tasks: 2 completed, exact authorized file and PNG bytes SHA-256 verified')
  print('PASS actual Companion read-only stdout: '+s['jobs'][0]['stdout'].strip())
  print('PASS local-only host/origin/header/auth isolation; POST execution and arbitrary routes blocked; viewer secret revoked; upstream credential not returned')
 finally:
  if node:node.terminate();node.wait(timeout=5)
  b.tearDown();g.shutdown();g.server_close();gt.join()
