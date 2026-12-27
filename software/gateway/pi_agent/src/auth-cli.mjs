/** Interactive owner login via the upstream Pi provider. No scraping/token import. */
import { createInterface } from "node:readline/promises";
import { Writable } from "node:stream";
import { createModels } from "@earendil-works/pi-ai/models";
import { openaiCodexProvider } from "@earendil-works/pi-ai/providers/openai-codex";
import { OwnerCredentials } from "./credentials.mjs";

process.umask(0o077);
const command=process.argv[2],directory=process.env.RIO_PI_CREDENTIAL_STORE;
if(!["login","logout","status"].includes(command)||!directory){console.error("Usage: RIO_PI_CREDENTIAL_STORE=<private-dir> node src/auth-cli.mjs login|logout|status");process.exit(2);}
if(command==="login"&&!process.stdin.isTTY){console.error("Interactive owner terminal required.");process.exit(2);}
const store=await OwnerCredentials.open(directory),models=createModels({credentials:store});models.setProvider(openaiCodexProvider());
const abort=new AbortController();process.once("SIGINT",()=>abort.abort());
async function ask(prompt){
  const secret=prompt.type==="secret"||prompt.type==="manual_code";
  // readline controls terminal echo; suppress characters for a pasted code.
  const sink=secret?new Writable({write(_chunk,_enc,cb){cb();}}):process.stdout;
  if(secret){sink.isTTY=true;sink.columns=process.stdout.columns||80;process.stdout.write(prompt.message+"\n");}
  if(prompt.type==="select"){console.log(prompt.message);for(const o of prompt.options)console.log(o.id+": "+o.label);}
  const rl=createInterface({input:process.stdin,output:sink,terminal:true});
  try{return (await rl.question(secret?"":prompt.type==="select"?"> ":prompt.message+" ",{signal:prompt.signal??abort.signal})).trim();}
  finally{rl.close();if(secret)process.stdout.write("\n");}
}
try{
  if(command==="status"){console.log(JSON.stringify({configured:(await store.list()).some(x=>x.providerId==="openai-codex")}));}
  if(command==="logout"){await store.delete("openai-codex");console.log("Local credential deleted; revoke provider access in your account if desired.");}
  if(command==="login"){
    console.log("Sign in only with your own ChatGPT account. This enables the selected subscription provider, subject to your plan's limits.");
    await models.login("openai-codex","oauth",{signal:abort.signal,prompt:ask,notify:event=>{
      if(event.type==="auth_url")console.log(event.url+"\n"+(event.instructions??""));
      else if(event.type==="device_code")console.log("Open "+event.verificationUri+" and enter "+event.userCode);
      else if(event.type==="info"||event.type==="progress")console.log(event.message);
    }});
    console.log("Owner credential configured in the local private store.");
  }
}catch{console.error("RiOS OAuth operation failed or was cancelled.");process.exitCode=2;}
finally{await store.close();}
