"""Owner-local launcher integrating original gateway and Agent v2 endpoints."""
import argparse, os, getpass
from ..rio_gateway import serve,serve_tls,provider_from_environment
from .api import install

def install_stack(server, phone_pair=None, connectors=False, trusted_devices=False):
    """Compose optional adapters on the same authenticated gateway."""
    install(server)
    if connectors:
        from ..connectors.native import install as install_connectors
        install_connectors(server)
    if phone_pair:
        from ..phone_link import install as install_phone
        return install_phone(server, phone_pair, trusted_devices=trusted_devices)


def main(default_engine="native"):
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--workspace",required=True)
    p.add_argument("--port",type=int,default=8765)
    p.add_argument("--tls-bind")
    p.add_argument("--tls-cert")
    p.add_argument("--tls-key")
    p.add_argument("--connect-url",help="Optional owner-local RiOS Connect bridge endpoint")
    p.add_argument("--connect-ca",help="Trusted CA PEM for Connect HTTPS")
    p.add_argument("--connect-label",default="rio-agent-v2")
    p.add_argument("--documents",action="store_true",help="Enable document previews for authorized task attachments")
    p.add_argument("--document-root",help="Explicit owner-approved file root; implies --documents")
    p.add_argument("--trusted-device-binding", action="store_true", help="Opt in to owner-confirmed phone binding")
    p.add_argument("--phone", action="store_true", help="Pair once on a private TLS endpoint")
    p.add_argument("--agent-engine", choices=("native","pi"), default=default_engine,
                   help="Select real Pi Durable or legacy planner (default: %(default)s)")
    p.add_argument("--pi-provider", choices=("deepseek","openai-codex"), default="deepseek")
    p.add_argument("--pi-model", help="Explicit Pi model (DeepSeek defaults to native configured model)")
    p.add_argument("--pi-credential-store", help="Private directory from explicit Pi subscription login, Codex only")
    p.add_argument("--connectors", action="store_true", help="Enable exact owner-reviewed read-only connector capabilities")
    args=p.parse_args()
    if args.trusted_device_binding and not args.phone:
        p.error("--trusted-device-binding requires --phone")
    if args.phone and not args.tls_bind:
        p.error("--phone requires a private TLS listener")
    if any((args.tls_bind,args.tls_cert,args.tls_key)) and not all((args.tls_bind,args.tls_cert,args.tls_key)):
        p.error("all TLS flags must be set")
    tok=os.getenv("RIO_GATEWAY_TOKEN","")
    provider=provider_from_environment()
    pi=None
    if args.agent_engine=="pi":
        from ..pi_bridge import local_provider
        try:
            pi=local_provider(args.workspace,provider,model_provider=args.pi_provider,
                              model=args.pi_model,credential_store=args.pi_credential_store)
        except (ValueError,OSError) as exc:
            p.error(str(exc))
    elif args.pi_provider!="deepseek" or args.pi_model or args.pi_credential_store:
        p.error("Pi options require --agent-engine pi")
    try:
        server=(serve_tls(args.workspace,tok,args.tls_bind,args.tls_cert,args.tls_key,args.port,
                          provider,planner_provider=pi) if args.tls_bind else
                serve(args.workspace,tok,args.port,provider,planner_provider=pi))
    except BaseException:
        if pi:pi.close()
        raise
    if pi:
        old_close=server.server_close
        def close():
            try:pi.close()
            finally:old_close()
        server.server_close=close
    with server:
        if args.connect_url:
            try:
                from ..connect_v2 import install as install_connect
                from companion.connect.gateway_client import ConnectClient
            except ImportError:p.error("Connect v2 is not installed in this checkout")
            # Explicit owner's local one-use pairing code; never passed in command arguments.
            code=getpass.getpass("Connect one-use pairing code: ")
            conn=ConnectClient.pair(args.connect_url,code,args.connect_label,ca=args.connect_ca)
            install_connect(server,conn)
        if args.documents or args.document_root:
            try:from services.document_preview.gateway_routes import install as install_documents
            except ImportError:p.error("Document preview gateway is not installed in this checkout")
            install_documents(server,root=args.document_root)
        import secrets
        pair = secrets.token_urlsafe(32) if args.phone else None
        install_stack(server, pair, connectors=args.connectors, trusted_devices=args.trusted_device_binding)
        if pair:
            from ..phone_link import show_setup
            show_setup(args.tls_cert, pair)
            del pair
        scheme="https" if args.tls_bind else "http"
        host=args.tls_bind or "127.0.0.1"
        print("RiOS gateway + "+("Pi Durable" if pi else "Agent v2")+" on "+scheme+"://"+host+":"+str(server.server_address[1]),flush=True)
        server.serve_forever()

if __name__=="__main__":main()
