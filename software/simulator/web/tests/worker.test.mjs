import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs/promises";
// Actual deployed worker when assets exist. Before root assembles its generated embed module,
// the fallback substitutes only the missing static import; network and routing code is unchanged.
let module;
try { module=await import("../dist/server/index.js"); }
catch(e){
 if(e.code!=="ERR_MODULE_NOT_FOUND"||!String(e.message).includes("assets.js"))throw e;
 const source=(await fs.readFile(new URL("../dist/server/index.js",import.meta.url),"utf8"))
   .replace('import * as embedded from "./assets.js";','const embedded={};');
 module=await import("data:text/javascript;base64,"+Buffer.from(source).toString("base64"));
}
const {makeWorker}=module;
const key="sk-test-fixture-not-an-api-key";
const BASE="https://private.test";
function make(fetcher){
 return makeWorker(fetcher, {"/index.html":{type:"text/html; charset=utf-8",body:"<h1>RiOS</h1>"}, "/seed.png":{type:"image/png",body:"AAECAw==",encoding:"base64",binary:true}});
}
const j=(x,status=200)=>new Response(JSON.stringify(x),{status,headers:{"Content-Type":"application/json"}});
function req(path,payload,opts={}){
 const headers={"Content-Type":"application/json",Authorization:"Bearer "+key,Origin:BASE,...opts.headers};
 if(opts.noKey)delete headers.Authorization;
 return new Request(BASE+path,{method:"POST",headers,body:JSON.stringify(payload)});
}
const chatPayload={messages:[{role:"user",content:"你好"}]};
test("static serving and missing key/origin/method/model bounds never call provider",async()=>{
 let calls=0;const w=make(async()=>{calls++;throw Error("secret fixture")});
 let r=await w.fetch(new Request(BASE+"/"));
 assert.equal(await r.text(),"<h1>RiOS</h1>");assert.match(r.headers.get("Content-Security-Policy"),/connect-src 'self'/);
 r=await w.fetch(new Request(BASE+"/seed.png"));assert.deepEqual([...new Uint8Array(await r.arrayBuffer())],[0,1,2,3]);
 r=await w.fetch(req("/api/chat",chatPayload,{noKey:true}));assert.equal(r.status,401);assert.equal((await r.json()).error,"key_required");
 r=await w.fetch(req("/api/chat",chatPayload,{headers:{Origin:"https://foreign.test"}}));assert.equal(r.status,403);
 r=await w.fetch(new Request(BASE+"/api/chat",{method:"OPTIONS"}));assert.equal(r.status,405);assert.equal(r.headers.get("Access-Control-Allow-Origin"),null);
 r=await w.fetch(req("/api/chat",{...chatPayload,model:"arbitrary-model"}));assert.equal(r.status,400);
 r=await w.fetch(req("/api/chat",{messages:[{role:"system",content:"bad"}]}));assert.equal(r.status,400);
 r=await w.fetch(req("/api/chat?key=no",chatPayload));assert.equal(r.status,400);
 r=await w.fetch(req("/api/chat",chatPayload,{headers:{"X-Rio-Api-Key":"different-test-key-001"}}));assert.equal(r.status,400);assert.equal((await r.json()).error,"key_conflict");
 assert.equal(calls,0);
});
test("actual chat wire and one simulation-only proposal",async()=>{
 let count=0;const w=make(async(url,init)=>{
  count++;assert.equal(url,"https://api.deepseek.com/chat/completions");assert.equal(init.headers.Authorization,"Bearer "+key);assert.equal(init.redirect,"error");
  const b=JSON.parse(init.body);assert.equal(b.model,"deepseek-flash");assert.equal(b.thinking.type,"disabled");assert.equal(b.stream,false);
  if(count===1)return j({choices:[{finish_reason:"stop",message:{content:"你好！"}}]});
  assert.equal(b.tools[0].function.name,"simulate_task");
  return j({choices:[{finish_reason:"tool_calls",message:{content:null,tool_calls:[{type:"function",function:{name:"simulate_task",arguments:JSON.stringify({kind:"code",title:"检查模拟代码"})}}]}}]});
 });
 let r=await w.fetch(req("/api/chat",chatPayload));assert.equal(r.status,200);assert.equal((await r.json()).text,"你好！");
 r=await w.fetch(req("/api/chat",{...chatPayload,agent:true},{noKey:true,headers:{"X-Rio-Api-Key":key}}));let p=(await r.json()).proposal;assert.equal(p.action,"simulate_task");assert.equal(p.simulated,true);assert.equal(p.requires_approval,true);
 assert.equal(count,2);
});
test("provider errors redacted and malformed tool rejected",async()=>{
 const w=make(async()=>new Response("SECRET "+key,{status:429}));let r=await w.fetch(req("/api/chat",chatPayload));
 assert.equal(r.status,429);assert.equal((await r.json()).error,"provider_rate_limit");
 const w2=make(async()=>j({choices:[{finish_reason:"tool_calls",message:{tool_calls:[{type:"function",function:{name:"shell",arguments:"{}"}}]}}]}));
 r=await w2.fetch(req("/api/chat",{...chatPayload,agent:true}));assert.equal(r.status,502);assert.equal((await r.json()).error,"invalid_proposal");
 const w3=make(async()=>{throw Error("PRIVATE "+key)});
 r=await w3.fetch(req("/api/chat",chatPayload));assert.equal(r.status,502);assert.ok(!(await r.text()).includes(key));
});
function silence(){
 const b=Buffer.alloc(44+9600);b.write("RIFF",0);b.writeUInt32LE(b.length-8,4);b.write("WAVEfmt ",8);b.writeUInt32LE(16,16);b.writeUInt16LE(1,20);b.writeUInt16LE(1,22);b.writeUInt32LE(24000,24);b.writeUInt32LE(48000,28);b.writeUInt16LE(2,32);b.writeUInt16LE(16,34);b.write("data",36);b.writeUInt32LE(9600,40);return b;
}
test("ASR validates mono WAV and forwards multipart only to fixed endpoint",async()=>{
 let count=0;const w=make(async(url,init)=>{
   count++;assert.equal(url,"https://api.deepseek.com/v1/tools/asr");assert.equal(init.headers.Authorization,"Bearer "+key);
   assert.ok(init.body instanceof FormData);const f=init.body.get("file");assert.equal(f.type,"audio/wav");assert.deepEqual(Buffer.from(await f.arrayBuffer()),silence());
   return j({request_id:"fixture",text:"语音协议测试",duration_ms:200});
 });
 const send=(body)=>w.fetch(new Request(BASE+"/api/asr",{method:"POST",headers:{Authorization:"Bearer "+key,"Content-Type":"audio/wav",Origin:BASE},body}));
 let bad=silence();bad.writeUInt16LE(2,22);let r=await send(bad);assert.equal(r.status,400);assert.equal(count,0);
 r=await send(silence());assert.equal(r.status,200);assert.deepEqual(await r.json(),{ok:true,text:"语音协议测试",duration_ms:200});assert.equal(count,1);
});
test("TTS PCM verified and wrapped to 24k mono WAV, digest present",async()=>{
 const w=make(async(url,init)=>{
  assert.equal(url,"https://api.deepseek.com/v1/tools/tts");assert.equal(JSON.parse(init.body).format,"pcm");
  return new Response(new Uint8Array(9600),{headers:{"Content-Type":"audio/pcm"}});
 });
 let r=await w.fetch(req("/api/tts",{text:"测试",voice_id:"tide",format:"wav"}));
 assert.equal(r.status,200);assert.equal(r.headers.get("Content-Type"),"audio/wav");assert.equal(r.headers.get("X-Sample-Rate"),"24000");assert.equal(r.headers.get("X-SHA256").length,64);
 assert.deepEqual(Buffer.from(await r.arrayBuffer()),silence());
 r=await w.fetch(req("/api/tts",{text:"测试",format:"pcm"}));assert.equal(r.headers.get("Content-Type"),"audio/pcm");assert.equal((await r.arrayBuffer()).byteLength,9600);
 const w2=make(async()=>new Response(new Uint8Array(3),{headers:{"Content-Type":"audio/pcm"}}));
 r=await w2.fetch(req("/api/tts",{text:"test"}));assert.equal(r.status,502);
});
test("new body-only authenticated transport: connection check, chat, WAV, failures",async()=>{
 const envelope=(path,payload,k=key)=>new Request(BASE+path,{method:"POST",headers:{"Content-Type":"application/json",Origin:BASE},body:JSON.stringify({api_key:k,payload})});
 let count=0;
 const w=make(async(url,init)=>{
   count++; assert.equal(init.headers.Authorization,"Bearer "+key); assert.equal(init.redirect,"error");
   if(url.endsWith("/user/balance")){assert.equal(init.method,"GET");assert.ok(!("body" in init));return j({is_available:true,balance_infos:[{currency:"CNY",total_balance:"9.15"}]});}
   if(url.endsWith("/chat/completions")){const payload=JSON.parse(init.body);assert(!('api_key' in payload));return j({choices:[{finish_reason:"stop",message:{content:"OK"}}]});}
   if(url.endsWith("/v1/tools/asr")){assert.deepEqual(Buffer.from(await init.body.get("file").arrayBuffer()),silence());return j({text:"测试",duration_ms:200});}
   if(url.endsWith("/v1/tools/tts")){assert.equal(JSON.parse(init.body).text,"test");return new Response(new Uint8Array(9600),{headers:{"Content-Type":"audio/pcm"}});}
   throw Error("unexpected path");
 });
 let r=await w.fetch(envelope("/api/check",{}));assert.equal(r.status,200);assert.deepEqual(await r.json(),{ok:true,available:true});
 r=await w.fetch(envelope("/api/chat",chatPayload));assert.equal((await r.json()).text,"OK");
 r=await w.fetch(envelope("/api/asr",silence().toString("base64")));assert.equal((await r.json()).text,"测试");
 r=await w.fetch(envelope("/api/tts",{text:"test"}));assert.equal(r.status,200);
 r=await w.fetch(envelope("/api/check",{},"short"));assert.equal(r.status,401);assert.equal((await r.json()).error,"key_required");assert.equal(count,4);
 const denied=make(async()=>new Response("DO NOT ECHO "+key,{status:401}));
 r=await denied.fetch(envelope("/api/check",{}));assert.equal(r.status,401);assert.deepEqual(await r.json(),{ok:false,error:"provider_auth"});
 const empty=make(async()=>j({is_available:false,balance_infos:[]}));r=await empty.fetch(envelope("/api/check",{}));assert.deepEqual(await r.json(),{ok:true,available:false});
});
