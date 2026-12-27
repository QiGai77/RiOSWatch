import {spawn} from "node:child_process";
import {createInterface} from "node:readline";
import {mkdtemp,rm} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join} from "node:path";
import test from "node:test";
import assert from "node:assert/strict";
import {OwnerCredentials} from "../src/credentials.mjs";
import {ownerModels} from "../src/kernel.mjs";

const sleep=ms=>new Promise(r=>setTimeout(r,ms));
async function temp(t){const dir=await mkdtemp(join(tmpdir(),"rios-pi-rpc-"));t.after(()=>rm(dir,{recursive:true,force:true}));return dir;}
function runner(dir){
  const p=spawn(process.execPath,["src/rpc.mjs"],{cwd:new URL("..",import.meta.url),env:{...process.env,RIO_PI_FIXTURE:"1",RIO_PI_STORAGE:dir,RIO_PI_ENABLE_LIVE:"0"},stdio:["pipe","pipe","pipe"]});
  const pending=new Map();let id=0;
  const lines=createInterface({input:p.stdout});
  lines.on("line",line=>{const r=JSON.parse(line);pending.get(r.id)?.(r);pending.delete(r.id);});
  const exit=new Promise(r=>p.once("exit",r));
  return {p,exit,async request(op,fields){const q={id:String(++id),op,...fields};const reply=new Promise(r=>pending.set(q.id,r));p.stdin.write(JSON.stringify(q)+"\n");return Promise.race([reply,new Promise((_,rej)=>{const timer=setTimeout(()=>rej(Error("RPC timeout "+op)),4000);timer.unref();})]);},async close(){p.stdin.end();await exit;}};
}
test("actual Pi JSONL process killed while parked, restored from SQLite, review gated",async t=>{
  const dir=await temp(t);let rpc=runner(dir);t.after(()=>{if(!rpc.p.killed)rpc.p.kill();});
  const scope="owner-job";
  const first=await rpc.request("submit",{scope,request_id:"request1",message:"hash report.txt"});
  assert.equal(first.ok,true);let gate;
  for(let i=0;i<100&&!gate;i++){const p=await rpc.request("pending",{scope});gate=p.result?.[0];if(!gate)await sleep(20);}
  assert.ok(gate);assert.equal((await rpc.request("status",{scope,submission_id:first.result.id})).result.status,"placed");
  rpc.p.kill("SIGKILL");await rpc.exit;
  rpc=runner(dir);
  const replay=await rpc.request("submit",{scope,request_id:"request1",message:"hash report.txt"});
  assert.equal(replay.result.id,first.result.id);
  assert.equal((await rpc.request("pending",{scope})).result[0].digest,gate.digest);
  const invalid=await rpc.request("decision",{scope,task_id:gate.taskId,digest:"0".repeat(64),allow:true});assert.equal(invalid.ok,false);
  const approved=await rpc.request("decision",{scope,task_id:gate.taskId,digest:gate.digest,allow:true});assert.equal(approved.ok,true);
  const final=await rpc.request("wait",{scope,submission_id:first.result.id});assert.equal(final.ok,true);assert.equal(final.result.status,"done");assert.match(final.result.text,/no device action executed/);
  const conflict=await rpc.request("submit",{scope,request_id:"request1",message:"other"});assert.equal(conflict.error,"request_conflict");
  await rpc.close();
});
test("subscription provider available only via explicitly provided owner credential store",async t=>{
  const dir=await temp(t);const store=await OwnerCredentials.open(dir);
  try{
    assert.deepEqual(await store.list(),[]);assert.throws(()=>ownerModels({allowSubscription:true}),/owner_credential_store_required/);
    const models=ownerModels({allowSubscription:true,credentials:store});
    assert.ok(models.getModel("deepseek","deepseek-flash"));
    assert.ok(models.getModels("openai-codex").length>0);
    assert.equal(await models.checkAuth("openai-codex"),undefined);
    const sample={type:"oauth",access:"fixture-access",refresh:"fixture-refresh",expires:Date.now()+1000};
    await store.modify("openai-codex",async()=>sample);
    assert.deepEqual(await store.list(),[{providerId:"openai-codex",type:"oauth"}]);
    await store.delete("openai-codex");assert.equal(await store.read("openai-codex"),undefined);
  }finally{await store.close();}
});

test("verified outcome survives sidecar crash before fresh second review settles",async t=>{
  const dir=await temp(t);let rpc=runner(dir);t.after(()=>{if(!rpc.p.killed)rpc.p.kill();});
  const scope="recovery-sequence",message="hash report.txt then hash other.txt";
  const first=await rpc.request("submit",{scope,request_id:"sequence",message});
  assert.equal(first.ok,true);
  async function gateAfter(id){for(let i=0;i<120;i++){let r=await rpc.request("pending",{scope});const g=r.result?.find(g=>g.taskId!==id);if(g)return g;await sleep(20);}throw Error("No distinct gate");}
  const g1=await gateAfter(0);
  const verified={state:"completed",artifact_verified:true};
  const malformed=await rpc.request("result",{scope,task_id:g1.taskId,digest:g1.digest,outcome:{...verified,content:"private"}});
  assert.equal(malformed.error,"invalid_decision");
  assert.equal((await rpc.request("result",{scope,task_id:g1.taskId,digest:g1.digest,outcome:verified})).ok,true);
  const g2=await gateAfter(g1.taskId);assert.equal(g2.target,"other.txt");
  rpc.p.kill("SIGKILL");await rpc.exit;rpc=runner(dir);
  const replay=await rpc.request("submit",{scope,request_id:"sequence",message});
  assert.equal(replay.result.id,first.result.id);
  const restored=await gateAfter(g1.taskId);assert.equal(restored.digest,g2.digest);
  const duplicate=await rpc.request("result",{scope,task_id:g1.taskId,digest:g1.digest,outcome:verified});assert.equal(duplicate.error,"approval_final");
  const denied=await rpc.request("decision",{scope,task_id:g2.taskId,digest:g2.digest,allow:false});assert.equal(denied.ok,true);
  const final=await rpc.request("wait",{scope,submission_id:first.result.id});assert.equal(final.result.status,"done");
  await rpc.close();
});

test("per-scope serialization prevents release from closing in-flight session and failed open releases cleanly",async()=>{
  const { PassThrough } = await import("node:stream");
  const { runRpc } = await import("../src/rpc.mjs");
  const input=new PassThrough(),output=new PassThrough();
  const lines=[];output.setEncoding("utf8");output.on("data",c=>lines.push(c));
  let closed=false,inFlight=false;
  const fakeKernel={
    async session(scope){
      if(scope==="bad-open")throw Error("unapproved_model");
      return {
        async submit(){
          inFlight=true;
          await new Promise(r=>setTimeout(r,40));
          if(closed)throw Error("db_closed_under_submit");
          inFlight=false;
          return {id:1};
        },
        pending(){return [];},
      };
    },
    async release(scope){
      if(scope==="s1"&&inFlight)throw Error("released_while_inflight");
      if(scope==="s1")closed=true;
    },
    async close(){},
  };
  const run=runRpc({kernel:fakeKernel,input,output});
  input.write(JSON.stringify({id:"1",op:"submit",scope:"s1",request_id:"r1",message:"hi"})+"\n");
  input.write(JSON.stringify({id:"2",op:"release",scope:"s1"})+"\n");
  input.write(JSON.stringify({id:"3",op:"release",scope:"bad-open"})+"\n");
  input.end();
  await run;
  const parsed=lines.join("").trim().split("\n").map(l=>JSON.parse(l)).sort((a,b)=>Number(a.id)-Number(b.id));
  assert.deepEqual(parsed.map(p=>[p.id,p.ok]),[["1",true],["2",true],["3",true]]);
});
