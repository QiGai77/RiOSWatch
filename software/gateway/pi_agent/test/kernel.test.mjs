import test from "node:test";
import assert from "node:assert/strict";
import { mkdtemp, rm } from "node:fs/promises";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { createModels } from "@earendil-works/pi-ai/models";
import { fauxProvider, fauxAssistantMessage, fauxToolCall } from "@earendil-works/pi-ai/providers/faux";
import { PiSession, PiKernel, deepseekModels } from "../src/kernel.mjs";

const sleep=ms=>new Promise(r=>setTimeout(r,ms));
function fixture(responses){
  const f=fauxProvider({provider:"test-fixture",models:[{id:"test",contextWindow:8192,maxTokens:512}]});
  const models=createModels();models.setProvider(f.provider);f.setResponses(responses);
  return {f,options:{models,model:{provider:"test-fixture",modelId:"test"},fixture:true}};
}
async function until(fn,limit=3000){const start=Date.now();for(;;){const result=await fn();if(result)return result;if(Date.now()-start>limit)throw Error("fixture timeout");await sleep(20);}}
async function temp(t){const d=await mkdtemp(join(tmpdir(),"rios-pi-test-"));t.after(()=>rm(d,{recursive:true,force:true}));return d;}
test("direct official Pi SDK: SQLite context and replay-safe request identity across reopen",async t=>{
  const directory=await temp(t),{f,options}=fixture([fauxAssistantMessage("第一轮"),(context)=>{assert.ok(JSON.stringify(context).includes("第一轮"));return fauxAssistantMessage("第二轮");}]);
  let s=await PiSession.open({directory,scope:"device-a",...options});
  try{const first=await s.submit("r1","记住第一轮");assert.equal((await s.wait(first.id)).text,"第一轮");await s.close();
    s=await PiSession.open({directory,scope:"device-a",...options});const retry=await s.submit("r1","记住第一轮");assert.equal(retry.id,first.id);assert.equal((await s.wait(retry.id)).text,"第一轮");
    await assert.rejects(s.submit("r1","不同的输入"),/request_conflict/);const second=await s.submit("r2","刚才是什么？");assert.equal((await s.wait(second.id)).text,"第二轮");assert.equal(f.state.callCount,2);
  }finally{await s.close();}
});
test("actual durable tool gate: persist pending review, reopen, bind digest, execute fixture once",async t=>{
  const directory=await temp(t);let approvals=0;const {f,options}=fixture([
    fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"file.hash",target:"report.txt"})],{stopReason:"toolUse"}),fauxAssistantMessage("已得到审核凭证，未执行设备操作。")
  ]);
  let s=await PiSession.open({directory,scope:"gate",...options,onApproved:()=>approvals++});
  try{
    const receipt=await s.submit("g1","请审核 report.txt 的哈希操作");
    const pending=await until(()=>s.pending()[0]);
    assert.equal(approvals,0);assert.equal(pending.target,"report.txt");
    await assert.rejects(s.decision(pending.taskId,"0".repeat(64),true),/approval_mismatch/);
    await s.close();s=await PiSession.open({directory,scope:"gate",...options,onApproved:()=>approvals++});
    assert.equal(approvals,0);assert.equal(s.pending()[0].digest,pending.digest);
    const retry=await s.submit("g1","请审核 report.txt 的哈希操作");assert.equal(retry.id,receipt.id);
    const ok=await s.decision(pending.taskId,pending.digest,true);assert.ok(ok);
    const response=await s.wait(retry.id);assert.equal(response.status,"done");assert.match(response.text,/未执行/);assert.equal(approvals,1);
    await assert.rejects(s.decision(pending.taskId,pending.digest,true),/approval_final/);
  }finally{await s.close();}
});
test("owner denial and abort do not execute pending review",async t=>{
  const directory=await temp(t);let approvals=0;const {options}=fixture([fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"file.hash",target:"a.txt"})],{stopReason:"toolUse"}),fauxAssistantMessage("被拒绝"),fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"file.hash",target:"b.txt"})],{stopReason:"toolUse"})]);
  const s=await PiSession.open({directory,scope:"deny",...options,onApproved:()=>approvals++});
  try{const a=await s.submit("deny1","请审核 a.txt");const g=await until(()=>s.pending()[0]);await s.decision(g.taskId,g.digest,false);assert.equal((await s.wait(a.id)).text,"被拒绝");assert.equal(approvals,0);
    const b=await s.submit("cancel2","请审核 b.txt");const g2=await until(()=>s.pending()[0]);await s.abort();await assert.rejects(s.decision(g2.taskId,g2.digest,true),/approval_final/);const end=await s.wait(b.id);assert.notEqual(end.status,"done");assert.equal(approvals,0);
  }finally{await s.close();}
});
test("parallel independent conversations, no cross-session replay or context",async t=>{
  const directory=await temp(t);const {options}=fixture([
    async context=>{await sleep(120);const v=JSON.stringify(context);return fauxAssistantMessage(v.includes("message A")?"A":"B");},
    async context=>{await sleep(120);const v=JSON.stringify(context);return fauxAssistantMessage(v.includes("message A")?"A":"B");}
  ]);
  const k=new PiKernel({directory,...options});
  try{const [a,b]=await Promise.all([k.session("scope-a"),k.session("scope-b")]);const [x,y]=await Promise.all([a.submit("shared-id","message A"),b.submit("shared-id","message B")]);const [m,n]=await Promise.all([a.wait(x.id),b.wait(y.id)]);assert.equal(m.text,"A");assert.equal(n.text,"B");assert.notEqual(a.path,b.path);}
  finally{await k.close();}
});
test("DeepSeek provider catalog is available without executing a paid request",()=>{
  const models=deepseekModels();assert.ok(models.getModel("deepseek","deepseek-flash"));
});
