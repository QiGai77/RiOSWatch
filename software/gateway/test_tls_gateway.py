import json,secrets,ssl,subprocess,tempfile,threading,unittest,urllib.request,urllib.error
from pathlib import Path
from rio_gateway import serve_tls, Provider

class TLSGatewayTest(unittest.TestCase):
    def test_tls_verification_auth_and_lan_boundary(self):
        with tempfile.TemporaryDirectory() as t:
            p=Path(t);cert=p/"cert.pem";key=p/"key.pem";token=secrets.token_urlsafe(32)
            subprocess.run(["openssl","req","-x509","-newkey","rsa:2048","-nodes","-days","1","-keyout",str(key),"-out",str(cert),"-subj","/CN=localhost","-addext","subjectAltName=IP:127.0.0.1,DNS:localhost"],check=True,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            for bad in ("0.0.0.0","8.8.8.8","224.0.0.1","100.128.0.1"):
                with self.assertRaises(ValueError):serve_tls(p/"work",token,bad,cert,key,port=0)
            # Tailscale/WireGuard CGNAT (100.64.0.0/10) must pass IP validation before bind
            with self.assertRaises(OSError):
                serve_tls(p/"work",token,"100.64.0.1",cert,key,port=0,provider=Provider())
            server=serve_tls(p/"work",token,"127.0.0.1",cert,key,port=0,provider=Provider())
            worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
            try:
                url=f"https://127.0.0.1:{server.server_address[1]}/v1/snapshot"
                trusted=ssl.create_default_context(cafile=str(cert))
                with self.assertRaises(urllib.error.URLError):urllib.request.urlopen(url,timeout=3)
                with self.assertRaises(urllib.error.HTTPError) as e:urllib.request.urlopen(url,context=trusted,timeout=3)
                self.assertEqual(e.exception.code,401)
                req=urllib.request.Request(url,headers={"Authorization":"Bearer "+token})
                with urllib.request.urlopen(req,context=trusted,timeout=3) as r:
                    body=json.loads(r.read());self.assertEqual(body["service"],"online");self.assertGreater(body["session_epoch"],0)
            finally:server.shutdown();server.server_close();worker.join()
if __name__=="__main__":unittest.main(verbosity=2)
