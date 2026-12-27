/** Owner-owned store for the Pi OAuth provider. Never inspect other apps' auth.
 * The host must choose an owner-private directory outside the project.
 */
import { mkdir, realpath, stat, chmod, open } from "node:fs/promises";
import { join, resolve } from "node:path";
import { DatabaseSync } from "node:sqlite";

const PROVIDER="openai-codex";
function provider(id){if(id!==PROVIDER)throw Error("unsupported_credential_provider");}
function credential(value){
  if(!value||value.type!=="oauth"||typeof value.access!=="string"||typeof value.refresh!=="string"||!Number.isFinite(value.expires))throw Error("invalid_oauth_credential");
  return value;
}
export class OwnerCredentials {
  static async open(directory){
    if(typeof directory!=="string"||!directory)throw Error("credential_directory_required");
    const path=resolve(directory);await mkdir(path,{recursive:true,mode:0o700});
    if(await realpath(path)!==path)throw Error("credential_directory_symlink");
    const info=await stat(path);if(process.platform!=="win32"&&(info.mode&0o077)!==0)throw Error("credential_directory_not_private");
    const file=join(path,"oauth.sqlite");
    let fh;try{fh=await open(file,"wx",0o600);}catch(e){if(e.code!=="EEXIST")throw e;}finally{await fh?.close();}
    if(await realpath(file)!==file)throw Error("credential_file_symlink");
    if(process.platform!=="win32")await chmod(file,0o600);
    return new OwnerCredentials(file);
  }
  constructor(file){this.db=new DatabaseSync(file);this.db.exec("PRAGMA busy_timeout=10000;PRAGMA journal_mode=DELETE;PRAGMA synchronous=FULL;CREATE TABLE IF NOT EXISTS credentials(provider TEXT PRIMARY KEY, data TEXT NOT NULL)");this.tail=Promise.resolve();}
  async read(id){if(id!==PROVIDER)return undefined;const row=this.db.prepare("SELECT data FROM credentials WHERE provider=?").get(id);return row?credential(JSON.parse(row.data)):undefined;}
  async list(){const value=await this.read(PROVIDER);return value?[{providerId:PROVIDER,type:"oauth"}]:[];}
  serialize(work){const task=this.tail.then(work,work);this.tail=task.catch(()=>{});return task;}
  async modify(id,fn,options={}){provider(id);return this.serialize(async()=>{
    if(options.signal?.aborted)throw Error("cancelled");
    this.db.exec("BEGIN IMMEDIATE");
    try{const before=await this.read(id);const next=await fn(before);if(options.signal?.aborted)throw Error("cancelled");if(next!==undefined)this.db.prepare("INSERT INTO credentials(provider,data) VALUES(?,?) ON CONFLICT(provider) DO UPDATE SET data=excluded.data").run(id,JSON.stringify(credential(next)));this.db.exec("COMMIT");return next??before;}
    catch(e){this.db.exec("ROLLBACK");throw e;}
  });}
  async delete(id){provider(id);return this.serialize(()=>this.db.prepare("DELETE FROM credentials WHERE provider=?").run(id));}
  async close(){await this.tail;this.db.close();}
}
