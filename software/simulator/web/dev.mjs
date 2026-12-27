import http from 'node:http';
import {spawnSync} from 'node:child_process';
const r=spawnSync(process.execPath,['build.mjs'],{stdio:'inherit'});
if(r.status!==0)process.exit(r.status||1);
const worker=(await import('./dist/server/index.js')).default;
const port=Number(process.env.PORT||process.argv[process.argv.indexOf('--port')+1]||4173);
const host=process.env.HOST||'0.0.0.0';
http.createServer(async (req,res)=>{
  try{
    const origin='http://'+(req.headers.host||'localhost:'+port);
    const chunks=[];let read=0;
    for await(const b of req){read+=b.length;if(read>2000000){res.writeHead(413).end();return;}chunks.push(b);}
    const headers=new Headers();for(const [k,v] of Object.entries(req.headers))if(v!==undefined)headers.set(k,Array.isArray(v)?v.join(', '):v);
    const q=new Request(new URL(req.url,origin),{method:req.method,headers,body:['GET','HEAD'].includes(req.method)?undefined:Buffer.concat(chunks)});
    const out=await worker.fetch(q,{},{});
    res.writeHead(out.status,Object.fromEntries(out.headers));res.end(Buffer.from(await out.arrayBuffer()));
  }catch{res.writeHead(500,{'Content-Type':'text/plain'}).end('Preview error');}
}).listen(Number.isFinite(port)?port:4173,host,()=>console.log('RiOS preview ready'));
