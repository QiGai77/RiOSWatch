import sys,threading,subprocess,tempfile,pathlib,http.client,json,time
from PIL import Image
ROOT=pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parent.parent/'gateway'))
from rio_gateway import serve
TOKEN='local-test-only-gateway-credential-12345'
with tempfile.TemporaryDirectory() as td:
 g=serve(td,TOKEN,port=0,step_delay=.01);threading.Thread(target=g.serve_forever,daemon=True).start()
 Image.new('RGB',(160,120),(37,145,215)).save(pathlib.Path(td)/'inbox'/'sample.png')
 for body in [{'request_id':'file-1','kind':'generate','name':'proof.txt','steps':2},{'request_id':'image-1','kind':'image','name':'sample.png'}]:
  c=http.client.HTTPConnection('127.0.0.1',g.server_port)
  c.request('POST','/v1/tasks',json.dumps(body),{'Content-Type':'application/json','Authorization':'Bearer '+TOKEN,'X-RIO-Session':str(g.gateway.epoch)});print(c.getresponse().read().decode(),flush=True);c.close()
 print('Browser fixture running at http://127.0.0.1:4179',flush=True)
 subprocess.run(['node','local-dev.mjs','--port','4179','--gateway-port',str(g.server_port)],cwd=ROOT)
