/* Trusted private stdio boundary: never expose this protocol as a public port.
 * The Python Gateway authenticates ownership and approval before calling it.
 */
import { createInterface } from "node:readline";
import { fileURLToPath } from "node:url";
import { resolve } from "node:path";
import { createModels } from "@earendil-works/pi-ai/models";
import { fauxProvider, fauxAssistantMessage, fauxToolCall } from "@earendil-works/pi-ai/providers/faux";
import { PiKernel, ownerModels } from "./kernel.mjs";
import { OwnerCredentials } from "./credentials.mjs";

const OPS={submit:["id","op","scope","request_id","message"],wait:["id","op","scope","submission_id"],status:["id","op","scope","submission_id"],pending:["id","op","scope"],decision:["id","op","scope","task_id","digest","allow"],result:["id","op","scope","task_id","digest","outcome"],cancel:["id","op","scope"],release:["id","op","scope"]};
const ID=/^[A-Za-z0-9_.-]{1,80}$/;
const SAFE_ERRORS=new Set(["invalid_id","invalid_message","invalid_submission","request_conflict","unknown_submission","invalid_decision","approval_mismatch","approval_expired","approval_final","session_capacity","bad_rpc","invalid_storage","unapproved_provider","unapproved_model","invalid_model_budget","scope_model_mismatch"]);
const send=(out,value)=>out.write(JSON.stringify(value)+"\n");
export async function runRpc({kernel,input=process.stdin,output=process.stdout}){
  const rl=createInterface({input,crlfDelay:Infinity});const active=new Set();const queues=new Map();
  async function work(line){
    let id=null;
    try{
      if(Buffer.byteLength(line,"utf8")>32768)throw Error("bad_rpc");
      const q=JSON.parse(line);
      if(!q||typeof q!=="object"||typeof q.id!=="string"||!ID.test(q.id))throw Error("bad_rpc");
      id=q.id;const keys=OPS[q.op];
      if(!keys||Object.keys(q).length!==keys.length||!keys.every(k=>Object.hasOwn(q,k)))throw Error("bad_rpc");
      if(q.op==="release"){await kernel.release(q.scope);send(output,{id,ok:true,result:{released:true}});return;}
      const s=await kernel.session(q.scope);let result;
      switch(q.op){
        case "submit":result=await s.submit(q.request_id,q.message);break;
        case "wait":result=await s.wait(q.submission_id);break;
        case "status":result=await s.status(q.submission_id);break;
        case "pending":result=s.pending();break;
        case "decision":result=await s.decision(q.task_id,q.digest,q.allow);break;
        case "result":result=await s.decision(q.task_id,q.digest,true,q.outcome);break;
        case "cancel":result=await s.abort();break;
      }
      send(output,{id,ok:true,result});
    }catch(e){send(output,{id,ok:false,error:SAFE_ERRORS.has(e?.message)?e.message:"pi_operation_failed"});}
  }
  function enqueue(line){
    let scope=null;
    try{const q=JSON.parse(line);if(q&&typeof q==="object"&&typeof q.scope==="string")scope=q.scope;}catch{}
    if(!scope)return work(line);
    const prev=queues.get(scope)??Promise.resolve();
    const next=prev.then(()=>work(line),()=>work(line));
    queues.set(scope,next);
    next.finally(()=>{if(queues.get(scope)===next)queues.delete(scope);});
    return next;
  }
  try{for await(const line of rl){
    if(active.size>=16){let id=null;try{const q=JSON.parse(line);if(typeof q?.id==="string"&&ID.test(q.id))id=q.id;}catch{}send(output,{id,ok:false,error:"rpc_busy"});continue;}
    const p=enqueue(line);active.add(p);p.finally(()=>active.delete(p));
  }}finally{
    // EOF can arrive while a durable gate is waiting. Closing leaves pending
    // work in storage rather than waiting forever or implicitly approving it.
    await Promise.allSettled(active);
    await kernel.close();
  }
}
function fixtureModels(){
  const f=fauxProvider({provider:"rios-fixture",models:[{id:"fixture",contextWindow:8192,maxTokens:512}]});
  const models=createModels();models.setProvider(f.provider);
  const step=(context)=>{
    const msgs=context.messages??[];const last=msgs.at(-1);
    if(last?.role==="toolResult"){
      const outcome=last.content?.find(c=>c.type==="text")?.text??"";
      let receipt;try{receipt=JSON.parse(outcome);}catch{}
      const user=msgs.filter(m=>m.role==="user").at(-1);
      const prompt=typeof user?.content==="string"?user.content:user?.content?.find(c=>c.type==="text")?.text??"";
      const pair=prompt.match(/^hash ([-A-Za-z0-9_.]+) then hash ([-A-Za-z0-9_.]+)$/i);
      if(pair&&receipt?.outcome?.state==="completed"&&receipt.target===pair[1])
        return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"file.hash",target:pair[2]})],{stopReason:"toolUse"});
      return fauxAssistantMessage(receipt?.outcome?"RIO fixture: "+receipt.outcome.state:"RIO fixture: review settled, no device action executed.");
    }
    let raw=last?.role==="user"?(typeof last.content==="string"?last.content:last.content?.filter(c=>c.type==="text").map(c=>c.text).join(" ")):"";
    raw=raw??"";
    if(raw.startsWith("{")){
      let envelope;try{envelope=JSON.parse(raw);}catch{}
      if(envelope?.rio_owner_skill&&typeof envelope.request==="string"){
        const skill=envelope.rio_owner_skill;
        if(envelope.request==="skill fixture acknowledgement"&&skill.instructions.includes("SKILL_FIXTURE_MARKER"))
          return fauxAssistantMessage("RIO skill fixture applied: "+skill.alias);
        if(envelope.request==="skill fixture deny"&&skill.instructions.includes("FIXTURE_INVENT_FILE"))
          return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"file.hash",target:"private.txt"})],{stopReason:"toolUse"});
        raw=envelope.request;
      }
    }
    const build=raw.match(/^build ([A-Za-z0-9_.-]+\/[A-Za-z0-9_.-]+)$/i);
    if(build)return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"build.project",target:build[1]})],{stopReason:"toolUse"});
    const mcp=raw.match(/^mcp\s+(.+)$/i);
    if(mcp)return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"mcp.call",target:mcp[1]})],{stopReason:"toolUse"});
    const hash=raw.match(/^hash ([-A-Za-z0-9_.]+)(?: then hash [-A-Za-z0-9_.]+)?$/i);
    if(hash)return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"file.hash",target:hash[1]})],{stopReason:"toolUse"});
    if(raw==="list workspace")return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:"workspace.list",target:"workspace"})],{stopReason:"toolUse"});
    const conn=raw.match(/^connector (github\.(?:repos|repo_search|issue_search|issues)|gmail\.(?:search|message_metadata|message)|calendar\.events|drive\.files) (.+)$/i);
    if(conn)return fauxAssistantMessage([fauxToolCall("rio_request_review",{action:conn[1],target:conn[2]})],{stopReason:"toolUse"});
    return fauxAssistantMessage("RIO fixture: "+raw);
  };
  f.setResponses(Array.from({length:512},()=>step));return models;
}
async function main(){
  process.umask(0o077);
  const dir=process.env.RIO_PI_STORAGE;
  if(!dir)throw Error("storage_required");
  const fixture=process.env.RIO_PI_FIXTURE==="1";let credentials;
  if(!fixture&&process.env.RIO_PI_ENABLE_LIVE!=="1")throw Error("live_disabled");
  const provider=fixture?"rios-fixture":(process.env.RIO_PI_PROVIDER??"deepseek");
  const subscription=provider==="openai-codex";
  const compatible=provider==="compatible"?{baseUrl:process.env.RIO_PI_COMPAT_BASE,modelId:process.env.RIO_PI_MODEL,key:process.env.RIO_PI_COMPAT_KEY??""}:undefined;
  if(subscription)credentials=await OwnerCredentials.open(process.env.RIO_PI_CREDENTIAL_STORE);
  const selectedModel=fixture?"fixture":(process.env.RIO_PI_MODEL??(subscription?"gpt-6-sol":"deepseek-flash"));
  const models=fixture?fixtureModels():ownerModels({allowSubscription:subscription,credentials,compatible,maxCalls:Number(process.env.RIO_PI_MAX_MODEL_CALLS??64)});
  if(!fixture&&!await models.checkAuth(provider))throw Error("owner_provider_not_configured");
  const kernel=new PiKernel({directory:dir,models,model:{provider,modelId:selectedModel},fixture,allowSubscription:subscription,allowCompatible:!!compatible});
  try{await runRpc({kernel});}finally{await credentials?.close();}
}
if(process.argv[1]&&resolve(process.argv[1])===fileURLToPath(import.meta.url)){
  main().catch(()=>{process.stderr.write("RiOS Pi runner unavailable or unconfigured.\n");process.exitCode=2;});
}
