"""RiOS Desktop owner-local controller. Private JSON stdio, never a network admin API."""
from __future__ import annotations
import contextlib, datetime, hashlib, hmac, ipaddress, json, os, re, secrets, shutil, ssl, subprocess, sys, threading, time
from pathlib import Path
from urllib.request import Request, build_opener, ProxyHandler, HTTPSHandler, HTTPRedirectHandler

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
from gateway.rio_gateway import serve, RiOSTLSServer, Provider, provider_from_environment
from gateway.pi_bridge import PiPlanProvider, SidecarRPC, local_provider

def thread_server(server):
    t=threading.Thread(target=server.serve_forever,daemon=True);t.start();return t
class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self,*a,**kw):return None

def fixture_provider(root):
    runner=ROOT/"gateway/pi_agent/src/rpc.mjs"
    node=shutil.which("node")
    if not node:raise ValueError("Bundled Pi runtime missing")
    env={k:os.environ[k] for k in ("PATH","SYSTEMROOT","SystemRoot","TEMP","TMP","HOME","USERPROFILE") if k in os.environ}
    env.update(RIO_PI_STORAGE=str(root/"pi-experiment"),RIO_PI_FIXTURE="1")
    rpc=SidecarRPC([node,str(runner)],env=env,cwd=runner.parents[1])
    try:
        if rpc.call("pending",scope="startup-check",timeout=10)!=[]:raise ValueError("Pi startup invalid")
        rpc.call("release",scope="startup-check")
    except BaseException:rpc.close();raise
    return PiPlanProvider(rpc,model_provider="fixture")

def safe_hostname(v):
    if not isinstance(v,str) or len(v)>180 or not re.fullmatch(r"[A-Za-z0-9](?:[A-Za-z0-9.-]*[A-Za-z0-9])?",v) or ".." in v:raise ValueError("Invalid public hostname")
    return v

def safe_identity(v):
    if not isinstance(v,str) or not re.fullmatch(r"[A-Za-z0-9_.-]{1,64}@[A-Za-z0-9][A-Za-z0-9.-]{0,179}",v) or ".." in v:raise ValueError("SSH target must be user@hostname")
    return v

def keyfile(path, data):
    fd=os.open(path,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600)
    with os.fdopen(fd,"wb") as f:f.write(data)

def tls_identity(root, host):
    """Owner-specific CA + leaf; never exports a private key or trust-any fallback."""
    from cryptography import x509
    from cryptography.hazmat.primitives import serialization, hashes
    from cryptography.hazmat.primitives.asymmetric import ec
    from cryptography.x509.oid import NameOID, ExtendedKeyUsageOID
    name=hashlib.sha256(host.encode()).hexdigest()[:16]
    directory=root/"tls"/name;directory.mkdir(parents=True,exist_ok=True)
    ca,cert,key=[directory/x for x in ("watch-ca.pem","gateway.pem","gateway-key.pem")]
    if any(p.exists() for p in (ca,cert,key)):
        if all(p.is_file() and not p.is_symlink() for p in (ca,cert,key)):return ca,cert,key
        raise ValueError("Incomplete TLS identity; review files before retrying")
    now=datetime.datetime.now(datetime.timezone.utc)
    ca_key=ec.generate_private_key(ec.SECP256R1());leaf=ec.generate_private_key(ec.SECP256R1())
    ca_name=x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,"RiOS owner gateway CA")])
    leaf_name=x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,host)])
    try:san=x509.IPAddress(ipaddress.ip_address(host))
    except ValueError:san=x509.DNSName(host)
    base=lambda subject,issuer,pub,days:x509.CertificateBuilder().subject_name(subject).issuer_name(issuer).public_key(pub).serial_number(x509.random_serial_number()).not_valid_before(now-datetime.timedelta(minutes=5)).not_valid_after(now+datetime.timedelta(days=days))
    ca_cert=base(ca_name,ca_name,ca_key.public_key(),730).add_extension(x509.BasicConstraints(ca=True,path_length=0),critical=True).add_extension(x509.KeyUsage(digital_signature=True,content_commitment=False,key_encipherment=False,data_encipherment=False,key_agreement=False,key_cert_sign=True,crl_sign=True,encipher_only=False,decipher_only=False),critical=True).sign(ca_key,hashes.SHA256())
    leaf_cert=base(leaf_name,ca_name,leaf.public_key(),365).add_extension(x509.BasicConstraints(ca=False,path_length=None),critical=True).add_extension(x509.SubjectAlternativeName([san]),critical=False).add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.SERVER_AUTH]),critical=False).sign(ca_key,hashes.SHA256())
    # CA signing key deliberately not persisted. Regeneration means re-pairing.
    keyfile(key,leaf.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
    keyfile(cert,leaf_cert.public_bytes(serialization.Encoding.PEM)+ca_cert.public_bytes(serialization.Encoding.PEM))
    keyfile(ca,ca_cert.public_bytes(serialization.Encoding.PEM))
    return ca,cert,key

class Controller:
    def __init__(self, data_root):
        self.root=Path(data_root).resolve();self.root.mkdir(parents=True,exist_ok=True)
        self.server=None;self.pi=None;self.thread=None;self.remote=None;self.remote_thread=None;self.ssh=None
        self.bridge=None;self.bridge_server=None;self.bridge_thread=None;self.connect_client=None
        self.token="";self.mode=None;self.origin="";self.ca=None;self.generation=0
        self.config=self.root/"remote.json"
        if not self.config.exists():
            self.config.write_text(json.dumps({"ssh_target":"user@your-vps.example.com","ssh_port":22,"public_host":"your-vps.example.com","public_port":8443,"identity_file":"","known_hosts_file":""},indent=2),encoding="utf-8")
    def start(self,mode,workspace,token):
        if self.server:raise ValueError("Gateway already running")
        if mode not in ("experiment","live") or not isinstance(token,str) or not re.fullmatch(r"[a-f0-9]{64}",token):raise ValueError("Invalid session")
        workspace=Path(workspace).expanduser().resolve()
        if workspace in (Path.home().resolve(),Path(workspace.anchor)):raise ValueError("Choose a dedicated project folder")
        workspace.mkdir(parents=True,exist_ok=True)
        # Keep the simulated workspace isolated from actual project files.
        g_root=(self.root/"experiment" if mode=="experiment" else self.root/"live")
        g_root.mkdir(exist_ok=True)
        self.token=token;self.mode=mode
        try:
            provider=Provider()
            if mode=="experiment":
                self.pi=fixture_provider(g_root)
            else:
                # No fake-provider fallback in live mode. The watch may explicitly
                # configure a compatible Pi endpoint using its own model editor.
                provider=provider_from_environment()
                if provider.endpoint:self.pi=local_provider(g_root,provider)
            self.server=serve(g_root,token,0,provider=provider,planner_provider=self.pi)
            if mode=="experiment":
                sample=self.server.gateway.inbox/"report.txt"
                if not sample.exists():sample.write_text("RiOS Desktop experimental sample. Not a sensor reading.\n",encoding="utf-8")
            else:
                self._install_companion(workspace)
            from gateway.agent_v2.__main__ import install_stack
            install_stack(self.server)
            try:
                from services.document_preview.gateway_routes import install as docs
                docs(self.server)
            except ImportError:pass
            self.thread=thread_server(self.server)
            self.generation+=1
            return self.status()
        except BaseException:self.stop();raise
    def _install_companion(self,workspace):
        # Owner has clicked Start Live and explicitly selected the workspace.
        # Pair the two loopback services; operator permission stays in this UI.
        from companion.connect.bridge import Bridge,server as companion_server
        from companion.connect.gateway_client import ConnectClient
        from gateway.connect_v2 import install
        self.bridge=Bridge(workspace,desktop=False)
        self.bridge_server=companion_server(self.bridge,port=0)
        self.bridge_thread=thread_server(self.bridge_server)
        self.connect_client=ConnectClient.pair(f"http://127.0.0.1:{self.bridge_server.server_port}",self.bridge.pair_code(),"RiOS Desktop")
        install(self.server,self.connect_client,self.pi)
    def status(self):
        r={"running":self.server is not None,"mode":self.mode or "stopped","remote":bool(self.ssh and self.ssh.poll() is None and self.origin),
           "origin":self.origin,"config":str(self.config),"ca":str(self.ca or "")}
        if self.server:
            g=self.server.gateway;r.update(port=self.server.server_port,epoch=g.epoch,task_count=len(g.tasks))
            if self.bridge:
                self.bridge.expire()
                with self.bridge.lock:
                    jobs=[j for j in self.bridge.jobs.values() if j.state=="pending"]
                    r["pc_review"]=jobs[0].public(include_output=False) if jobs else None
                    r["pc_connected"]=any(s.id==self.connect_client._session for s in self.bridge.sessions.values())
        return r
    def approve_pc(self,jid,digest,allow):
        if not self.bridge or type(allow) is not bool:raise ValueError("No paired PC")
        return self.bridge.decide(jid,digest,allow)
    def _start_tls(self,host,custom=None):
        if not self.server:raise ValueError("Start gateway first")
        ca,cert,key=custom or tls_identity(self.root,host)
        context=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER);context.minimum_version=ssl.TLSVersion.TLSv1_2
        context.load_cert_chain(str(cert),str(key))
        # A second transport, not a second Gateway. Exact same epoch, tasks,
        # connector scopes, approvals and documents as the desktop simulator.
        self.remote=RiOSTLSServer(("127.0.0.1",0),self.server.RequestHandlerClass,context)
        self.remote.gateway=self.server.gateway
        self.remote.daemon_threads=True
        self.remote_thread=thread_server(self.remote)
        self.ca=ca
        return self.remote.server_port
    def start_remote(self):
        if self.remote or self.ssh:raise ValueError("Remote already started")
        if not self.server:raise ValueError("Start gateway first")
        # Bounded explicit file owned by the desktop user, not remote input.
        if self.config.stat().st_size>16384:raise ValueError("Remote config too large")
        cfg=json.loads(self.config.read_text(encoding="utf-8"))
        if set(cfg)-{"ssh_target","ssh_port","public_host","public_port","identity_file","known_hosts_file"} or not {"ssh_target","ssh_port","public_host","public_port","identity_file"}<=set(cfg):raise ValueError("Invalid remote configuration")
        target=safe_identity(cfg["ssh_target"]);host=safe_hostname(cfg["public_host"])
        ssh_port=cfg["ssh_port"];port=cfg["public_port"]
        if type(port) is not int or not 1024<=port<=65535 or type(ssh_port) is not int or not 1<=ssh_port<=65535:raise ValueError("Use public port 1024-65535")
        ssh=shutil.which("ssh")
        if not ssh:raise ValueError("Windows OpenSSH Client is required")
        identity=cfg["identity_file"]
        known_hosts=cfg.get("known_hosts_file","")
        if known_hosts and (not isinstance(known_hosts,str) or not Path(known_hosts).is_file()):raise ValueError("Verified SSH known_hosts file not found")
        if identity and (not isinstance(identity,str) or not Path(identity).is_file()):raise ValueError("SSH identity file not found")
        try:
            local=self._start_tls(host)
            args=[ssh,"-F","none","-N","-T","-o","BatchMode=yes","-o","StrictHostKeyChecking=yes","-o","ExitOnForwardFailure=yes","-o","ConnectTimeout=8","-o","ServerAliveInterval=15","-o","ServerAliveCountMax=3","-o","ForwardAgent=no","-p",str(ssh_port)]
            if identity:args.extend(("-i",str(Path(identity).resolve()),"-o","IdentitiesOnly=yes"))
            if known_hosts:args.extend(("-o","UserKnownHostsFile="+str(Path(known_hosts).resolve())))
            # No SSH command execution; only this single reverse TCP forwarding.
            args.extend(("-R",f"0.0.0.0:{port}:127.0.0.1:{local}",target))
            self.ssh=subprocess.Popen(args,stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
            origin=f"https://{host}:{port}"
            ctx=ssl.create_default_context(cafile=str(self.ca));ctx.minimum_version=ssl.TLSVersion.TLSv1_2
            opener=build_opener(NoRedirect(),ProxyHandler({}),HTTPSHandler(context=ctx))
            end=time.monotonic()+18
            while time.monotonic()<end:
                if self.ssh.poll() is not None:raise ValueError("SSH failed; verify relay SSH key, known_hosts and forwarding permission")
                try:
                    with opener.open(Request(origin+"/v1/snapshot",headers={"Authorization":"Bearer "+self.token}),timeout=2) as r:
                        result=json.loads(r.read(512*1024))
                    if result.get("session_epoch")==self.server.gateway.epoch:
                        self.origin=origin;return self.status()
                except (OSError,ValueError):pass
                time.sleep(.4)
            raise ValueError("Public TLS probe failed; check relay firewall, DNS and GatewayPorts")
        except BaseException:self.stop_remote();raise
    def stop_remote(self):
        self.origin=""
        if self.ssh:
            self.ssh.terminate()
            try:self.ssh.wait(3)
            except subprocess.TimeoutExpired:self.ssh.kill();self.ssh.wait()
            self.ssh=None
        if self.remote:
            self.remote.shutdown();self.remote_thread.join(2)
            self.remote.gateway=None # shared owner gateway survives remote disconnect
            self.remote.server_close();self.remote=None;self.remote_thread=None
        self.ca=None
        return self.status()
    def stop(self):
        self.stop_remote()
        if self.server:
            if self.thread:self.server.shutdown();self.thread.join(2)
            self.server.server_close();self.server=None;self.thread=None
        if self.pi:self.pi.close();self.pi=None
        if self.bridge_server:
            self.bridge_server.shutdown();self.bridge_thread.join(2);self.bridge_server.server_close()
            self.bridge_server=None
        if self.bridge:self.bridge.close();self.bridge=None
        self.connect_client=None;self.mode=None;self.token=""
        return self.status()

def main():
    import argparse
    p=argparse.ArgumentParser();p.add_argument("--data-root",required=True);a=p.parse_args()
    # Bundled Windows runtime has Pi's node beside Python. Use this explicit
    # binary path; no installation, elevated shell or public listener.
    bundle=ROOT.parent
    node_home=bundle/"node"
    if (node_home/"node.exe").is_file():os.environ["PATH"]=str(node_home)+os.pathsep+os.environ.get("PATH","")
    protocol=sys.stdout
    with contextlib.redirect_stdout(sys.stderr):
        c=Controller(a.data_root)
        try:
            for raw in sys.stdin:
                request={}
                try:
                    if len(raw)>65536:raise ValueError("Command too large")
                    request=json.loads(raw);op=request["op"]
                    if op=="start":result=c.start(request["mode"],request["workspace"],request["token"])
                    elif op=="status":result=c.status()
                    elif op=="start_remote":result=c.start_remote()
                    elif op=="stop_remote":result=c.stop_remote()
                    elif op=="pc_decide":result=c.approve_pc(request["id"],request["digest"],request["allow"])
                    elif op=="stop":result=c.stop()
                    elif op=="exit":break
                    else:raise ValueError("Unknown local control")
                    response={"ok":True,"op":op,"result":result}
                except Exception as e:
                    response={"ok":False,"op":request.get("op","unknown"),"error":str(e)[:200] if isinstance(e,ValueError) else "Operation failed; check prerequisites"}
                print(json.dumps(response,ensure_ascii=True,separators=(",",":")),file=protocol,flush=True)
        finally:c.stop()
if __name__=="__main__":main()
