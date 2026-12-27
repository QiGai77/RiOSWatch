"""Local or explicitly owner-bound TLS gateway with the native document module installed."""
import argparse,os,sys
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from gateway.rio_gateway import serve,serve_tls,provider_from_environment
from services.document_preview.gateway_routes import install

def main():
    p=argparse.ArgumentParser();p.add_argument("--workspace",required=True);p.add_argument("--root");p.add_argument("--port",type=int,default=8765)
    p.add_argument("--tls-bind");p.add_argument("--tls-cert");p.add_argument("--tls-key")
    a=p.parse_args();token=os.getenv("RIO_GATEWAY_TOKEN","");provider=provider_from_environment()
    if a.tls_bind:
        if not a.tls_cert or not a.tls_key:p.error("TLS certificate/key required")
        server=serve_tls(a.workspace,token,a.tls_bind,a.tls_cert,a.tls_key,a.port,provider=provider)
    else:server=serve(a.workspace,token,a.port,provider=provider)
    install(server,a.root)
    try:server.serve_forever()
    finally:server.server_close()
if __name__=="__main__":main()
