/* Owner-local ONLY viewer. The hosted worker has no private-network routes. */
import http from 'node:http';import {spawnSync} from 'node:child_process';import {randomBytes,createHash} from 'node:crypto';import {fileURLToPath} from 'node:url';
const here=fileURLToPath(new URL('.',import.meta.url));process.chdir(here);
const flag=(name,fallback)=>{const i=process.argv.indexOf(name);const n=i<0?fallback:Number(process.argv[i+1]);if(!Number.isInteger(n)||n<1||n>65535)throw Error('Invalid local port');return n};
const port=flag('--port',4173),gatewayPort=flag('--gateway-port',8765),companionPort=flag('--companion-port',8767);if([gatewayPort,companionPort].includes(port))throw Error('Use a distinct viewer port');
const build=spawnSync(process.execPath,['build.mjs'],{stdio:'inherit'});if(build.status!==0)process.exit(1);const worker=(await import('./dist/server/index.js')).default;
const origin='http://127.0.0.1:'+port,host='127.0.0.1:'+port;const sessions=new Map();const TTL=15*60*1000;
const safeHeaders={'Content-Type':'application/json; charset=utf-8','Cache-Control':'no-store','X-Content-Type-Options':'nosniff','Referrer-Policy':'no-referrer','Content-Security-Policy':"default-src 'none'; frame-ancestors 'none'"};
class LocalError extends Error{constructor(code,status=400){super(code);this.code=code;this.status=status}}
const bad=(code,status)=>{throw new LocalError(code,status)},send=(res,status,obj)=>res.writeHead(status,safeHeaders).end(JSON.stringify(obj));
function prune(){for(const [k,v]of sessions)if(v.expires<=Date.now())sessions.delete(k)}
function checkHost(req){if(req.headers.host!==host||req.socket.remoteAddress!=='127.0.0.1')bad('local_only',403);const o=req.headers.origin;if(o&&o!==origin)bad('origin_denied',403);if(req.headers['sec-fetch-site']&& !['same-origin','none'].includes(req.headers['sec-fetch-site']))bad('origin_denied',403);}
function checkLocal(req){checkHost(req);if(req.headers['x-rio-local']!=='1')bad('local_viewer_required',403)}
function pickSession(req){prune();const m=/^Bearer ([A-Za-z0-9_-]{43})$/.exec(req.headers.authorization||'');const s=m&&sessions.get(m[1]);if(!s)bad('viewer_expired',401);return [m[1],s]}
const exact=(obj,fields)=>obj&&typeof obj==='object'&&!Array.isArray(obj)&&Object.keys(obj).length===fields.length&&fields.every(x=>Object.hasOwn(obj,x));
async function body(req,max=4096){if((req.headers['content-type']||'').split(';')[0]!=='application/json')bad('json_required',415);let n=0,parts=[];for await (const c of req){n+=c.length;if(n>max)bad('body_limit',413);parts.push(c)}try{return JSON.parse(Buffer.concat(parts).toString('utf8'))}catch{bad('bad_json',400)}}
async function upstream(source,path,{token='',method='GET',data=null,epoch=null,limit=1024*1024,binary=false}={}){
 // Destination is a fixed loopback IP and operator-assigned port, never a browser-supplied URL.
 const p=source==='gateway'?gatewayPort:companionPort;const u='http://127.0.0.1:'+p+path;
 const headers={Accept:binary?'application/octet-stream':'application/json'};if(token)headers.Authorization='Bearer '+token;if(epoch!==null)headers['X-RIO-Session']=String(epoch);if(data!==null)headers['Content-Type']='application/json';
 try{const r=await fetch(u,{method,headers,body:data!==null?JSON.stringify(data):undefined,redirect:'error',signal:AbortSignal.timeout(8000)});if(!r.ok){await r.body?.cancel();bad('upstream_'+(r.status===401?'auth':r.status===403?'forbidden':r.status===409?'session_mismatch':r.status===404?'not_found':'unavailable'),r.status===401?401:r.status===403?403:r.status===409?409:r.status===404?404:502)}
 const decl=Number(r.headers.get('content-length'));if(decl>limit)bad('upstream_limit',502);const reader=r.body.getReader(),chunks=[];let n=0;try{for(;;){const{done,value}=await reader.read();if(done)break;n+=value.length;if(n>limit){await reader.cancel();bad('upstream_limit',502)}chunks.push(Buffer.from(value))}}finally{reader.releaseLock()}const bytes=Buffer.concat(chunks);if(binary)return {bytes,headers:r.headers};if((r.headers.get('content-type')||'').split(';')[0]!=='application/json')bad('upstream_format',502);let j;try{j=JSON.parse(bytes.toString('utf8'))}catch{bad('upstream_format',502)}if(!j||typeof j!=='object'||Array.isArray(j)||j.ok===false)bad('upstream_format',502);return j;
 }catch(e){if(e instanceof LocalError)throw e;bad('upstream_unavailable',502)}
}
async function connect(req,res){const data=await body(req);const source=data?.source;if(!['companion','gateway'].includes(source))bad('bad_source');let token,expires=Date.now()+TTL;
 if(exact(data,['source','token'])){if(typeof data.token!=='string'||!/^[!-~]{24,256}$/.test(data.token))bad('bad_credential');token=data.token}
 else if(source==='companion'&&exact(data,['source','pair_code'])){if(typeof data.pair_code!=='string'||!/^[A-Za-z0-9-]{4,20}$/.test(data.pair_code))bad('bad_pair_code');const b=await upstream(source,'/v1/pair',{method:'POST',data:{code:data.pair_code,label:'RiOS Local read-only viewer'}});if(typeof b.token!=='string'||!/^[!-~]{24,256}$/.test(b.token))bad('upstream_format',502);token=b.token;if(Number.isFinite(b.expires_in))expires=Math.min(expires,Date.now()+Math.max(1,b.expires_in)*1000)}
 else bad('bad_fields');
 // Validate that this exact credential can view its authorized owner session.
 const snap=await upstream(source,source==='gateway'?'/v1/snapshot':'/v1/status',{token});
 if(source==='gateway'&&(!Number.isInteger(snap.session_epoch)||snap.session_epoch<1))bad('upstream_format',502);
 if(source==='companion'&&Number.isFinite(snap.expires_in))expires=Math.min(expires,Date.now()+Math.max(1,snap.expires_in)*1000);prune();if(sessions.size>=4)bad('viewer_limit',429);
 const viewer=randomBytes(32).toString('base64url');sessions.set(viewer,{source,token,expires,epoch:source==='gateway'?snap.session_epoch:null,last:0});
 // Upstream credential never leaves this local process. Return only limited viewer capability.
 return send(res,200,{ok:true,source,viewer,expires_in:Math.max(1,Math.floor((expires-Date.now())/1000))});
}
async function local(req,res,path){checkLocal(req);if(path==='/local/capabilities'&&req.method==='GET')return send(res,200,{ok:true,read_only:true,sources:['gateway','companion']});
 if(path==='/local/connect'&&req.method==='POST')return connect(req,res);
 const [viewer,s]=pickSession(req);
 if(path==='/local/disconnect'&&req.method==='POST'){const p=await body(req);if(!exact(p,[]))bad('bad_fields');sessions.delete(viewer);return send(res,200,{ok:true})}
 if(req.method!=='GET')bad('read_only',405);
 if(path==='/local/snapshot'){
  if(Date.now()-s.last<450)bad('viewer_rate_limit',429);s.last=Date.now();
  if(s.source==='gateway'){
   const snapshot=await upstream('gateway','/v1/snapshot',{token:s.token});if(!Number.isInteger(snapshot.session_epoch)||snapshot.session_epoch<1)bad('upstream_format',502);s.epoch=snapshot.session_epoch;
   // Only owner-selected read-only status; exclude identifiers and notification bodies.
   let phone=null,notifications=null;
   try{const f=await upstream('gateway','/v1/phone/watch/status',{token:s.token,epoch:s.epoch,limit:32768});if(typeof f.connected==='boolean'){phone={connected:f.connected,media:f.media&&typeof f.media==='object'?{state:typeof f.media.state==='string'?f.media.state.slice(0,32):'unknown',app:typeof f.media.app==='string'?f.media.app.slice(0,80):'',control:f.media.control===true}:null}}}catch{}
   try{const f=await upstream('gateway','/v1/watch/snapshot',{token:s.token,epoch:s.epoch,limit:262144});const items=Array.isArray(f.notifications)?f.notifications:Array.isArray(f.notifications?.items)?f.notifications.items:null;if(items)notifications=items.slice(0,12).filter(v=>v&&typeof v==='object').map(v=>({title:typeof v.title==='string'?v.title.slice(0,120):'',app:typeof v.app==='string'?v.app.slice(0,80):''}))}catch{}
   return send(res,200,{ok:true,source:'gateway',session_epoch:s.epoch,tasks:Array.isArray(snapshot.tasks)?snapshot.tasks.slice(0,6):[],attachments:Array.isArray(snapshot.attachments)?snapshot.attachments.slice(0,96):[],daily:{phone,notifications},fetched_at:Date.now()});
  }
  const status=await upstream('companion','/v1/status',{token:s.token});const r=await upstream('companion','/v1/jobs',{token:s.token});if(!Array.isArray(r.jobs))bad('upstream_format',502);return send(res,200,{ok:true,source:'companion',workspace:typeof status.workspace==='string'?status.workspace.slice(0,80):'',jobs:r.jobs.slice(-64),fetched_at:Date.now()});
 }
 let match=/^\/local\/attachment\/([1-9][0-9]{0,9})\/([1-9][0-9]{0,9})$/.exec(path),image=/^\/local\/job-image\/([a-f0-9]{12})$/.exec(path),raw;
 if(match&&s.source==='gateway'&&s.epoch!==null&&match.slice(1).every(n=>Number(n)<=0xffffffff))raw=await upstream('gateway',`/v1/tasks/${match[1]}/attachments/${match[2]}`,{token:s.token,epoch:s.epoch,binary:true,limit:8*1024*1024});
 else if(image&&s.source==='companion')raw=await upstream('companion',`/v1/jobs/${image[1]}/image`,{token:s.token,binary:true,limit:8*1024*1024});
 else bad('route_not_allowed',404);
 const hash=createHash('sha256').update(raw.bytes).digest('hex');const expected=raw.headers.get('X-SHA256');if(expected&&(!/^[a-f0-9]{64}$/i.test(expected)||expected.toLowerCase()!==hash))bad('attachment_hash_mismatch',502);
 // Do not ever serve active HTML/SVG as navigable content. Browser gets bytes and a digest.
 return res.writeHead(200,{...safeHeaders,'Content-Type':'application/octet-stream','Content-Disposition':'attachment','X-SHA256':hash,'Content-Length':String(raw.bytes.length)}).end(raw.bytes);
}
const server=http.createServer(async(req,res)=>{try{checkHost(req);const url=new URL(req.url,origin);if(url.origin!==origin)bad('local_only',403);if(url.pathname.startsWith('/local/')){if(url.search||url.hash)bad('query_not_allowed');return await local(req,res,url.pathname)}
 // Normal simulator and existing explicit DeepSeek/Weather endpoints. No gateway credentials
 // are forwarded to the worker, even if a browser sends a viewer token accidentally.
 const chunks=[];let n=0;for await(const c of req){n+=c.length;if(n>2000000)bad('body_limit',413);chunks.push(c)}const h=new Headers();for(const [k,v]of Object.entries(req.headers))if(v!==undefined&&!['authorization','x-rio-local'].includes(k))h.set(k,Array.isArray(v)?v.join(', '):v);
 const request=new Request(url,{method:req.method,headers:h,body:['GET','HEAD'].includes(req.method)?undefined:Buffer.concat(chunks)});const out=await worker.fetch(request,{},{});res.writeHead(out.status,Object.fromEntries(out.headers));res.end(Buffer.from(await out.arrayBuffer()));
 }catch(e){if(res.headersSent){res.end();return}send(res,e instanceof LocalError?e.status:500,{ok:false,error:e instanceof LocalError?e.code:'local_viewer_error'})}});
// 127.0.0.1 ONLY, no environment variable can change bind address.
server.listen(port,'127.0.0.1',()=>console.log(`RiOS owner-local read-only viewer: ${origin}`));
