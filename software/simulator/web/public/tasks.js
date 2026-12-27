/* RiOS online SIMULATION: local queue and generated sample artifacts, never device I/O. */
(function(){
 "use strict";
 const K={general:["任务","#abc8f8","#303a4d"],pcb:["PCB设计","#9fdbb1","#234236"],schematic:["原理图","#9bdcda","#284348"],cad:["CAD模型","#a5caff","#303f59"],pdf:["PDF报告","#f0a7a7","#493337"],word:["Word文档","#adcaff","#283b56"],sheet:["电子表格","#a2e0b3","#284438"],slides:["演示文稿","#efc894","#493a2c"],code:["代码","#d1b8fc","#393349"],search:["资料研究","#a8c7fa","#29394e"],web:["浏览器","#9cddd8","#263e43"],computer:["电脑操作","#a8c7fa","#29394e"],phone:["手机操作","#92d8e6","#263e49"],music:["音乐","#d1b9f5","#41324f"],reminder:["日程提醒","#f0cd91","#473b2d"],file:["文件整理","#e7d296","#39382c"],image:["图片","#b9e4bc","#30473a"],message:["消息","#b1c9f2","#293953"]};
 const S={running:"Working",paused:"Paused",waiting:"Approval",done:"Complete",failed:"Failed",cancelled:"Cancelled"};
 const terminal=s=>["done","failed","cancelled"].includes(s);
 const esc=v=>String(v??"").replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
 const clean=(s,n)=>String(s??"").replace(/[\x00-\x1f\x7f\u202a-\u202e\u2066-\u2069]/g," ").slice(0,n);
 const exact=(s,n)=>typeof s==="string"&&s.trim()&&s.length<=n&&!/[\x00-\x1f\x7f\u202a-\u202e\u2066-\u2069]/.test(s);
 let tasks=[],serial=0,pageIndex=0,expanded=true,selected=null,attachmentPage=0,attachmentKind="files",currentRio=null,screenshotAsset=null,last=Date.now(),timer=null;
 const uid=()=> "sim-"+(++serial)+"-"+Math.random().toString(36).slice(2,9);
 function snapshot(t){return {...t,approval:t.approval?{...t.approval}:null,artifacts:t.artifacts.map(x=>({...x}))};}
 const get=id=>tasks.find(t=>t.id===id)||null;
 const list=()=>tasks.map(snapshot);
 const active=()=>tasks.filter(t=>t.state==="running"||t.state==="waiting").length;
 function notify(){window.dispatchEvent(new CustomEvent("rio:tasks-changed",{detail:{tasks:list(),active:active()}}));if(currentRio&&["tasks","task","approval","attachments"].includes(currentRio.state?.page))currentRio.render?.();}
 function dispose(t){for(const a of t.artifacts)if(a.url?.startsWith("blob:"))URL.revokeObjectURL(a.url);}
 function blob(name,mime,content,source="模拟任务生成的示例文件"){
  const b=new Blob([content],{type:mime});return {id:uid(),name,mime,bytes:b.size,url:URL.createObjectURL(b),type:"files",source};
 }
 function makePdf(text){
  const safe=String(text).replace(/[^ -~]/g,"?").replace(/[\\()]/g,"\\$&").slice(0,80);
  const stream="BT /F1 20 Tf 40 750 Td (RiOS SIMULATION) Tj 0 -32 Td /F1 12 Tf ("+safe+") Tj 0 -24 Td (Example output only. No real device task executed.) Tj ET";
  const objs=["<< /Type /Catalog /Pages 2 0 R >>","<< /Type /Pages /Kids [3 0 R] /Count 1 >>","<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>","<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>","<< /Length "+stream.length+" >>\nstream\n"+stream+"\nendstream"];
  let doc="%PDF-1.4\n",offset=[0];objs.forEach((o,i)=>{offset.push(doc.length);doc+=(i+1)+" 0 obj\n"+o+"\nendobj\n";});
  const start=doc.length;doc+="xref\n0 6\n0000000000 65535 f \n"+offset.slice(1).map(n=>String(n).padStart(10,"0")+" 00000 n \n").join("")+"trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n"+start+"\n%%EOF\n";return doc;
 }
 function resultFile(t){
  const info="RiOS SIMULATION / 示例输出\n任务："+t.title+"\n状态：模拟完成，未访问真实电脑、手机或账户。\n\n"+t.resultText;
  const id=t.id.split("-")[1];
  switch(t.kind){
   case "pdf":return blob("RiOS-example-"+id+".pdf","application/pdf",makePdf(t.title));
   case "word":return blob("RiOS-example-"+id+".rtf","application/rtf","{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0 Arial;}}\\f0\\fs32 RiOS SIMULATION\\par\\fs22 Example document. No real device task executed.\\par}");
   case "sheet":return blob("RiOS-example-"+id+".csv","text/csv","\ufeff项目,模拟状态,进度\n示例任务,完成,100\n真实远控,未执行,0\n");
   case "cad":return blob("RiOS-example-"+id+".dxf","application/dxf","999\nRiOS SIMULATION - SAMPLE ONLY\n0\nSECTION\n2\nENTITIES\n0\nLINE\n8\n0\n10\n0\n20\n0\n30\n0\n11\n40\n21\n25\n31\n0\n0\nCIRCLE\n8\n0\n10\n20\n20\n12\n30\n0\n40\n8\n0\nENDSEC\n0\nEOF\n");
   case "pcb":case "schematic":return blob("RiOS-example-"+id+".svg","image/svg+xml",'<svg xmlns="http://www.w3.org/2000/svg" width="640" height="460"><rect width="640" height="460" fill="#17212a"/><text x="30" y="42" fill="#fff" font-size="22">RiOS SIMULATION - illustrative only</text><rect x="110" y="100" width="420" height="270" rx="28" fill="#24664a" stroke="#b1e3bc" stroke-width="4"/><rect x="250" y="180" width="135" height="112" rx="8" fill="#162723"/><g stroke="#dbd79c" stroke-width="5" fill="none"><path d="M148 144H230L270 184M148 242H250M385 210H490M385 258H490M330 292V342"/></g><g fill="#d7d28a"><circle cx="146" cy="144" r="8"/><circle cx="146" cy="242" r="8"/><circle cx="490" cy="210" r="8"/><circle cx="490" cy="258" r="8"/><circle cx="330" cy="342" r="8"/></g><text x="110" y="407" fill="#b8c7c1" font-size="16">Example illustration, not a validated circuit or manufacturing file.</text></svg>');
   case "code":return blob("RiOS-example-"+id+".js","text/javascript","// RiOS SIMULATION: safe standalone example, no device I/O\nconst data = [18, 24, 31, 42];\nconsole.log(data.reduce((a,b)=>a+b,0)/data.length);\n");
   default:return blob("RiOS-example-"+id+".txt","text/plain",info);
  }
 }
 function complete(t){if(t.state!=="running")return;t.progress=100;t.state="done";t.elapsed=t.duration;t.artifacts.push(resultFile(t));
  const shot=screenshotAsset||(t.kind==="pcb"||t.kind==="schematic"?"sample-pcb.png":t.approval?"sample-approval.png":"sample-preview.png");
  t.artifacts.push({id:uid(),name:"RiOS-LVGL-示例截图.png",mime:"image/png",type:"shots",url:shot,bytes:null,source:"项目原生LVGL DEMO framebuffer（示例，不是真实电脑/手机画面）"});
  notify();
 }
 function tick(){const now=Date.now(),dt=Math.max(0,Math.min(60000,now-last));last=now;
  let changed=false;
  for(const t of tasks){if(t.state==="waiting"&&t.approval&&now>=t.approval.expires){t.state="cancelled";t.approval.status="expired";changed=true;continue;}
   if(t.state==="running"){t.elapsed=Math.min(t.elapsed+dt,t.duration);t.progress=Math.min(99,Math.floor(100*t.elapsed/t.duration));if(t.elapsed>=t.duration)complete(t);}}
  if(changed)notify();paintProgress();
 }
 function ensureTimer(){if(!timer){last=Date.now();timer=setInterval(tick,150);}}
 function create(spec={},confirmed=null){
  if(!spec||typeof spec!=="object")throw Error("无效模拟任务参数");
  if(tasks.length>=12){const i=tasks.findLastIndex(t=>terminal(t.state));if(i<0)throw Error("模拟任务队列已满（12项）");dispose(tasks[i]);tasks.splice(i,1);}
  const kind=Object.hasOwn(K,spec.kind)?spec.kind:"general",req=!!spec.requiresApproval||kind==="computer"||kind==="phone";
  let approval=confirmed?{id:uid(),action:confirmed.action,scope:confirmed.scope,expires:0,status:"approved"}:null;
  if(req&&!confirmed){const action=spec.action??"模拟"+K[kind][0],scope=spec.scope??"仅在浏览器内生成示例结果；不访问真实设备";
   if(!exact(action,64)||!exact(scope,128))throw Error("确认范围必须完整且不含控制字符");
   approval={id:uid(),action,scope,expires:Date.now()+60000,status:"pending"};
  }
  const duration=Number.isFinite(spec.durationMs)?Math.max(1500,Math.min(60000,spec.durationMs)):15000;
  const t={id:uid(),kind,title:clean(spec.title||K[kind][0],64),subtitle:clean(spec.subtitle||"RiOS 模拟任务",96),resultText:clean(spec.resultText||"示例任务输出。",4096),duration,elapsed:0,progress:0,state:req&&!confirmed?"waiting":"running",approval,artifacts:[],simulated:true,created:Date.now()};
  tasks.unshift(t);pageIndex=0;expanded=true;ensureTimer();notify();return t.id;
 }
 const consumedProposals=new WeakSet();
 function addSimulated(proposal,Rio){
  if(!proposal||typeof proposal!=="object"||proposal.simulated!==true||!exact(proposal.action,100)||!exact(proposal.scope,200)||consumedProposals.has(proposal))throw Error("无效或已使用的模拟任务确认");
  let params;try{params=typeof proposal.params==="string"?JSON.parse(proposal.params):proposal.params??{};}catch{throw Error("无效模拟任务参数");}
  if(!params||typeof params!=="object"||Array.isArray(params))throw Error("无效模拟任务参数");
  let encoded;try{encoded=JSON.stringify(params);}catch{throw Error("无效模拟任务参数");}
  if(encoded.length>4000)throw Error("模拟任务参数过长");
  const hint=(proposal.action+" "+encoded).toLowerCase();let kind="general";
  for(const pair of [[/pcb|电路板|布线/,"pcb"],[/原理图|schematic/,"schematic"],[/cad|建模|blender/,"cad"],[/pdf|论文|报告/,"pdf"],[/word|docx|文档/,"word"],[/excel|sheet|csv|表格/,"sheet"],[/ppt|slides|演示/,"slides"],[/代码|code|python|javascript|编程/,"code"],[/安卓|android|手机|phone/,"phone"],[/电脑|windows|computer|pc[. ]/,"computer"],[/搜索|检索|search/,"search"],[/浏览器|web|网页/,"web"],[/音乐|music/,"music"],[/日程|提醒|calendar/,"reminder"],[/图片|image/,"image"],[/文件|file/,"file"],[/消息|message/,"message"]])if(pair[0].test(hint)){kind=pair[1];break;}
  const id=create({title:proposal.action,subtitle:proposal.scope,kind,durationMs:10000+Math.min(8000,encoded.length*3),resultText:"确认后运行的本地模拟任务。仅生成示例文件，不访问真实设备或账户。"},proposal);
  consumedProposals.add(proposal);currentRio=Rio||currentRio;return id;
 }
 function mutate(id,from,to){const t=get(id);if(!t||!from.includes(t.state))return false;t.state=to;if(to==="cancelled"&&t.approval?.status==="pending")t.approval.status="cancelled";notify();return true;}
 function approve(id,proposalId){const t=get(id);if(!t||t.state!=="waiting"||t.approval?.id!==proposalId||t.approval.status!=="pending"||Date.now()>=t.approval.expires)return false;t.approval.status="approved";t.state="running";notify();return true;}
 function reject(id,proposalId){const t=get(id);if(!t||t.state!=="waiting"||t.approval?.id!==proposalId||t.approval.status!=="pending"||Date.now()>=t.approval.expires)return false;t.approval.status="rejected";t.state="cancelled";notify();return true;}
 function setScreenshotAsset(url){if(typeof url==="string"&&/^\/?(?:assets\/)?[A-Za-z0-9_.\/-]+\.png$/.test(url)&&!url.includes(".."))screenshotAsset=url;else screenshotAsset=null;}
 function example(){create({kind:"pdf",title:"Course report",subtitle:"Sample PDF document",durationMs:14000});create({kind:"code",title:"Build firmware",subtitle:"Simulated firmware build",durationMs:52000});create({kind:"pcb",title:"PCB review",subtitle:"Simulated schematic and layout review",durationMs:60000});}
 function icons(kind,size=56){
  const path={
   pcb:'<rect x="7" y="10" width="50" height="44" rx="7"/><rect x="23" y="22" width="20" height="20" rx="3"/><path d="M12 19h8l4 5m-12 21h8l4-7m19-12h9m-9 11h9M28 17v5m10-5v5m-10 20v5m10-5v5"/><circle cx="13" cy="16" r="2"/><circle cx="51" cy="48" r="2"/>',
   schematic:'<path d="M9 18h12l3-5 6 10 6-10 6 5h13v28H9V18m19 28v-8m8 8v-8M9 32h12m22 0h12"/><circle cx="9" cy="18" r="2"/><circle cx="55" cy="46" r="2"/>',
   cad:'<path d="M32 7 55 20v24L32 57 9 44V20L32 7Zm0 26v24m0-24 23-13M32 33 9 20"/>',
   pdf:'<path d="M17 8h22l12 12v35H17zM39 8v12h12"/><rect x="9" y="32" width="46" height="15" rx="4"/><text x="32" y="43" text-anchor="middle" fill="currentColor" stroke="none" font-size="10" font-family="Arial" font-weight="bold">PDF</text>',
   word:'<path d="M22 8h21l10 10v38H22zM43 8v10h10M35 27h11m-11 9h11m-11 9h11"/><rect x="9" y="20" width="25" height="28" rx="5"/><path d="m14 27 4 14 4-9 4 9 4-14"/>',
   sheet:'<rect x="12" y="10" width="40" height="44" rx="6"/><path d="M12 23h40M12 35h40M12 44h40M24 23v31m14-31v31"/>',
   slides:'<rect x="8" y="8" width="48" height="35" rx="5"/><path d="M32 43v12m-12 0h24M16 33l12-13 8 8 10-11"/><circle cx="20" cy="21" r="3"/>',
   code:'<rect x="7" y="11" width="50" height="43" rx="7"/><path d="m23 24-9 9 9 9m18-18 9 9-9 9M36 20l-8 26"/>',
   search:'<circle cx="27" cy="27" r="15"/><path d="m38 38 16 16"/>',
   web:'<rect x="8" y="10" width="48" height="44" rx="7"/><path d="M8 22h48"/><circle cx="15" cy="16" r="1"/><circle cx="21" cy="16" r="1"/><path d="M20 36h24M32 29v15"/>',
   computer:'<rect x="7" y="10" width="50" height="36" rx="5"/><path d="M32 46v9m-12 0h24M13 36h38"/>',
   phone:'<rect x="17" y="5" width="30" height="54" rx="7"/><path d="M27 10h10M28 53h8M23 18h18v24H23z"/>',
   music:'<path d="M26 47V16l26-7v31m-26 7c0 5-7 8-12 6s-3-8 2-10c4-1 7 0 10 4Zm26-7c0 5-7 8-12 6s-3-8 2-10c4-1 7 0 10 4ZM26 23l26-7"/>',
   reminder:'<rect x="9" y="13" width="46" height="42" rx="7"/><path d="M19 6v13M45 6v13M9 26h46m-34 12 7 7 15-15"/>',
   file:'<path d="M7 18h20l5 6h25v28H7zM7 18v-6h18l6 6h19v6"/>',
   image:'<rect x="8" y="10" width="48" height="44" rx="7"/><circle cx="22" cy="23" r="5"/><path d="m10 47 15-15 10 10 9-13 12 15"/>',
   message:'<path d="M9 12h46v35H25L12 57V47H9zM18 24h28M18 33h20"/>',
   general:'<rect x="9" y="12" width="46" height="42" rx="8"/><path d="M18 24h28M18 34h20m-15 9 5 5 11-12"/>'
  }[kind]||'';
  return '<svg width="'+size+'" height="'+size+'" viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">'+path+'</svg>';
 }
 function tiny(name){const svg={back:'<path d="m15 5-7 7 7 7"/>',right:'<path d="m9 5 7 7-7 7"/>',plus:'<path d="M12 5v14M5 12h14"/>',down:'<path d="m5 9 7 7 7-7"/>',up:'<path d="m5 15 7-7 7 7"/>',camera:'<rect x="3" y="6" width="18" height="14" rx="3"/><path d="m7 6 2-3h6l2 3"/><circle cx="12" cy="13" r="4"/>',folder:'<path d="M3 7V5h6l3 3h9v12H3z"/>',check:'<path d="m5 12 4 4L19 6"/>',x:'<path d="m6 6 12 12M18 6 6 18"/>',minus:'<path d="M5 12h14"/>'}[name]||"";return '<svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">'+svg+'</svg>';}
 function style(){if(document.getElementById("rt-css"))return;const el=document.createElement("style");el.id="rt-css";el.textContent=`
 .rt{position:absolute;inset:0;color:#f0eef6;font:18px/1.3 system-ui,-apple-system,"Segoe UI",sans-serif;overflow:hidden}
 .rt *{box-sizing:border-box}.rt button,.rt a{font:inherit;color:inherit;border:0;cursor:pointer;text-decoration:none;background:none;padding:0}
 .rt .sim{position:absolute;left:175px;top:20px;width:116px;text-align:center;color:#e9c984;letter-spacing:.07em;font-size:12px;font-weight:600}
 .rt .nav{position:absolute;width:48px;height:48px;display:grid;place-items:center;color:#c4c7d3;border-radius:50%}.rt .nav:hover{background:#323641}
 .rt .island{position:absolute;left:96px;top:58px;width:274px;height:62px;border-radius:32px;background:#292d35;display:flex;align-items:center;padding:0 20px;gap:10px;border:1px solid #444c59;text-align:left}
 .rt .island.active,.rt .card.active{border:2px solid transparent;background:linear-gradient(#292d35,#292d35) padding-box,linear-gradient(105deg,#8ca7db,#bd98cf,#d9a6bf,#89c5b7,#8ca7db) border-box;background-size:100% 100%,300% 300%;animation:rt-border 4s linear infinite}
 @keyframes rt-border{0%{background-position:0 0,0% 50%}100%{background-position:0 0,100% 50%}}
 .rt .dot{width:9px;height:9px;background:#bbc6fc;border-radius:50%;flex:none}.rt .head-count{margin-left:auto;font-size:16px;color:#c1c5d2;white-space:nowrap}
 .rt .card{position:absolute;left:65px;width:336px;height:108px;border-radius:34px;background:#292d35;display:flex;align-items:center;padding:11px;gap:12px;text-align:left;border:2px solid transparent;overflow:hidden}
 .rt .tile{width:84px;height:84px;border-radius:22px;display:grid;place-items:center;flex:none}.rt .copy{min-width:0;flex:1;align-self:stretch;position:relative;padding:1px 8px 12px 0}
 .rt .kind{font-size:15px;line-height:19px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.rt .title{font-size:21px;line-height:27px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;color:#f6f3f8}
 .rt .state{font-size:16px;line-height:22px;color:#bbc8f3}.rt .state.done{color:#a8e6b9}.rt .state.waiting{color:#efc787}.rt .state.failed{color:#f1a29f}.rt .state.cancelled,.rt .state.paused{color:#a7a8b5}
 .rt .track{height:7px;border-radius:8px;position:absolute;left:0;right:7px;bottom:4px;background:#4a4d58;overflow:hidden}.rt .fill{height:100%;border-radius:8px;background:linear-gradient(105deg,#a4c5f7,#cfb3f3,#efbed4,#f1c9a9,#b2dfc8,#a4c5f7);background-size:200% 100%;animation:rt-progress 2.2s linear infinite;transition:width .18s linear}
 @keyframes rt-progress{to{background-position:200% 0}}.rt .paused .fill{animation-play-state:paused}
 .rt .result{position:absolute;right:5px;bottom:-3px;width:23px;height:23px;border-radius:50%;display:grid;place-items:center;background:#43584b;color:#a6e6bd}.rt .result.fail{background:#58383b;color:#f2aaa7}.rt .result.cancel{background:#454750;color:#b6b9c4}.rt .result svg{width:17px}
 .rt .pager{position:absolute;top:370px;left:125px;width:216px;height:52px;display:flex;justify-content:space-between;align-items:center;font-size:15px;color:#babdcb}
 .rt .pager button{width:48px;height:48px;display:grid;place-items:center;border-radius:50%}.rt .pager button:disabled{opacity:.25;cursor:default}
 .rt .center{position:absolute;top:210px;left:82px;width:302px;text-align:center;color:#c7c9d4}.rt .center button,.rt .pill{padding:11px 22px;border-radius:999px;background:#b9c8f7;color:#283149;font-weight:600;display:inline-flex;align-items:center;justify-content:center}
 .rt .backbar{position:absolute;left:92px;top:66px;width:282px;height:48px;border-radius:28px;background:#292d35;display:flex;align-items:center;justify-content:center;gap:10px;font-size:22px}.rt .backbar svg{position:absolute;left:16px}
 .rt .detail{position:absolute;left:71px;top:125px;width:324px;height:230px;border-radius:34px;background:#292d35;padding:15px;border:2px solid transparent;overflow:hidden}.rt .detail.active{border:2px solid transparent;background:linear-gradient(#292d35,#292d35) padding-box,linear-gradient(105deg,#8ca7db,#bd98cf,#d9a6bf,#89c5b7,#8ca7db) border-box;background-size:100% 100%,300% 300%;animation:rt-border 4s linear infinite}
 .rt .detail-top{display:flex;gap:12px}.rt .detail-top .copy{padding:0;min-width:0}.rt .subtitle{height:42px;font-size:16px;line-height:20px;color:#bbc0ce;margin-top:12px;overflow:hidden;display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical}
 .rt .delivery{display:flex;gap:7px;margin-top:8px;align-items:center}.rt .delivery button{width:68px;height:48px;border-radius:24px;display:flex;gap:6px;align-items:center;justify-content:center;background:#393e48;font-size:17px;flex:none}.rt .delivery button:disabled{opacity:.45;cursor:default}
 .rt .detail .track{left:174px;right:18px;bottom:20px}.rt .detail .result{right:15px;bottom:15px}.rt .controls{position:absolute;left:75px;right:75px;top:366px;display:flex;gap:10px;justify-content:center}.rt .controls button{min-width:118px;height:50px;border-radius:26px;background:#bac9f7;color:#2a3451;font-size:18px}.rt .controls button.danger{background:#523e47;color:#f5b8c5}
 .rt .approval-box{position:absolute;left:72px;right:72px;top:129px;height:213px;border-radius:27px;padding:14px 18px;background:#292d35;overflow:auto;text-align:center;overflow-wrap:anywhere}.rt .approval-box small{font-size:12px;color:#d0c18e}.rt .approval-box h3{font-size:20px;color:#f2cc90;margin:8px 0 10px}.rt .approval-box p{font-size:16px;line-height:1.45;margin:8px 0}
 .rt .attachment-list{position:absolute;left:86px;right:86px;top:134px;height:207px;overflow:auto;padding:0 3px 6px}.rt .attachment-row{width:100%;height:58px;background:#303744!important;border-radius:24px;display:flex;align-items:center;text-align:left;gap:11px;padding:8px 14px!important;margin-bottom:8px}.rt .attachment-row .desc{min-width:0;flex:1}.rt .attachment-row strong{font-weight:500;font-size:15px;display:block;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.rt .attachment-row small{display:block;font-size:12px;color:#babdc8}
 .rt .attach-label{position:absolute;top:116px;left:95px;right:95px;text-align:center;font-size:13px;color:#aab1c2}.rt .attach-hero{position:absolute;left:93px;right:93px;top:146px;height:173px;display:flex;align-items:center;justify-content:center;flex-direction:column;text-align:center;gap:8px}.rt .attach-hero img{max-height:155px;max-width:260px;border-radius:13px;object-fit:contain}.rt .attach-hero small{font-size:11px;color:#aeb4bf}.rt .file-preview{font-size:15px;padding:20px;background:#313744;border-radius:22px;overflow-wrap:anywhere}
 .rt .attach-footer{position:absolute;left:92px;right:92px;top:350px;display:flex;gap:8px;justify-content:center}.rt .attach-footer .pill{font-size:16px;padding:10px 17px}
 `;document.head.appendChild(el);}
 const btn=(act,attrs,html,cls="")=>'<button type="button" class="'+cls+'" data-action="'+act+'" '+attrs+'>'+html+"</button>";
 const nav=(act,attrs,html,x,y)=>btn(act,attrs+' style="left:'+x+'px;top:'+y+'px"',html,"nav");
 const badge='<div class="sim">DEMO</div>';
 const backbar=(act,attrs,title)=>btn(act,attrs,tiny("back")+esc(title),"backbar");
 function tile(t){const k=K[t.kind]||K.general;const native=["pcb","pdf","code"].includes(t.kind);return '<div class="tile" style="color:'+k[1]+';background:'+k[2]+'">'+(native?'<img src="tile-'+t.kind+'.png" alt="" draggable="false">':icons(t.kind))+'</div>';}
 function result(t){const cls=t.state==="done"?"":t.state==="failed"?" fail":" cancel";return '<span class="result'+cls+'">'+tiny(t.state==="done"?"check":t.state==="failed"?"x":"minus")+'</span>';}
 function bar(t){return terminal(t.state)?result(t):'<div class="track '+t.state+'"><div class="fill" data-task-progress="'+esc(t.id)+'" style="width:'+t.progress+'%"></div></div>';}
 function typeText(t){const k=K[t.kind]||K.general;const label={pcb:"PCB design",schematic:"Schematic",cad:"CAD model",pdf:"PDF document",word:"Word document",sheet:"Spreadsheet",slides:"Presentation",code:"Code",search:"Research",computer:"Computer",phone:"Phone",music:"Music",reminder:"Reminder",web:"Web",file:"File",image:"Image",message:"Message",general:"Task"}[t.kind]||k[0];return '<div class="kind" style="color:'+k[1]+'">'+esc(label)+'</div>';}
 function copy(t){return '<div class="copy">'+typeText(t)+'<div class="title">'+esc(t.title)+'</div><div class="state '+t.state+'">'+S[t.state]+'</div>'+bar(t)+'</div>';}
 function card(t,i){return btn("task-open",'data-id="'+esc(t.id)+'" style="top:'+(132+i*120)+'px"',tile(t)+copy(t)+'<span class="card-chevron">'+tiny("right")+'</span>',"card "+(t.state==="running"?"active":""));}
 function wrap(html){return '<section class="rt">'+badge+html+'</section>';}
 function drawList(){
  const pages=Math.max(1,Math.ceil(tasks.length/2));pageIndex=Math.min(pageIndex,pages-1);let opening=expanded;
  let header='<button type="button" data-action="task-toggle" class="island '+(active()?"active":"")+'" style="top:'+(opening?58:198)+'px"><i class="dot"></i><strong>Tasks</strong><span class="head-count">'+active()+' active</span>'+tiny(opening?"up":"down")+'</button>';
  header+=nav("task-home","",tiny("back"),48,82)+nav("task-demo","",tiny("plus"),370,82);
  if(!opening)return wrap(header+'<div class="center" style="top:275px;font-size:16px">点击查看模拟任务</div>');
  if(!tasks.length)return wrap(header+'<div class="center"><p>暂无任务</p>'+btn("task-demo","","运行示例任务","pill")+'</div>');
  return wrap(header+tasks.slice(pageIndex*2,pageIndex*2+2).map(card).join("")+'<div class="pager">'+btn("task-prev",pageIndex===0?"disabled":"",tiny("back"))+'<span>'+(pageIndex+1)+' / '+pages+'</span>'+btn("task-next",pageIndex+1===pages?"disabled":"",tiny("right"))+'</div>');
 }
 function drawDetail(t){
  const shots=t.artifacts.filter(a=>a.type==="shots"),files=t.artifacts.filter(a=>a.type==="files");
  const buttons=t.state==="waiting"?btn("task-review",'data-id="'+esc(t.id)+'"',"查看确认",""):t.state==="running"?btn("task-pause",'data-id="'+esc(t.id)+'"',"Pause")+btn("task-cancel",'data-id="'+esc(t.id)+'"',"Stop","danger"):t.state==="paused"?btn("task-resume",'data-id="'+esc(t.id)+'"',"继续")+btn("task-cancel",'data-id="'+esc(t.id)+'"',"取消","danger"):"";
  return wrap(backbar("task-list","","Tasks")+'<div class="detail '+(t.state==="running"?"active":"")+'"><div class="detail-top">'+tile(t)+'<div class="copy">'+typeText(t)+'<div class="title">'+esc(t.title)+'</div><div class="state '+t.state+'">'+S[t.state]+'</div></div></div><div class="subtitle">'+esc(t.subtitle)+'</div><div class="delivery">'+btn("task-shots",'data-id="'+esc(t.id)+'" '+(shots.length?"":"disabled"),tiny("camera")+shots.length)+btn("task-files",'data-id="'+esc(t.id)+'" '+(files.length?"":"disabled"),tiny("folder")+files.length)+'</div>'+bar(t)+'</div><div class="controls">'+buttons+'</div>');
 }
 function drawApproval(t){
  if(t.state!=="waiting"||!t.approval)return drawDetail(t);
  const p=t.approval;
  return wrap(backbar("task-open",'data-id="'+esc(t.id)+'"',"确认操作")+'<div class="approval-box"><small>仅模拟 · 不会控制真实设备</small><h3>'+esc(p.action)+'</h3><p>'+esc(p.scope)+'</p><small data-approval-expiry="'+esc(t.id)+'">'+Math.max(0,Math.ceil((p.expires-Date.now())/1000))+' 秒有效</small></div><div class="controls">'+btn("task-reject",'data-id="'+esc(t.id)+'" data-value="'+esc(p.id)+'"',"拒绝","danger")+btn("task-approve",'data-id="'+esc(t.id)+'" data-value="'+esc(p.id)+'"',"确认模拟")+'</div>');
 }
 function drawAttachments(t,params){
  const artifactId=params?.artifactId||params?.artifact||null,found=t.artifacts.find(a=>a.id===artifactId);
  const attrs='data-id="'+esc(t.id)+'" data-value="'+esc(attachmentKind)+'"';
  if(found){const preview=(found.type==="shots"||found.mime==="image/svg+xml")?'<img src="'+esc(found.url)+'" alt="模拟输出示例截图"><small>'+esc(found.source)+'</small>':'<div class="file-preview">'+icons(t.kind,36)+'<div>'+esc(found.name)+'</div><small>'+esc(found.mime)+' · '+(found.bytes??0)+' B</small></div>';
   return wrap(backbar("task-attach-back",attrs,"附件")+'<div class="attach-hero">'+preview+'</div><div class="attach-footer"><a class="pill" href="'+esc(found.url)+'" download="'+esc(found.name)+'">下载示例</a></div>');
  }
  const entries=t.artifacts.filter(a=>a.type===attachmentKind),pages=Math.max(1,Math.ceil(entries.length/3));attachmentPage=Math.min(attachmentPage,pages-1);
  return wrap(backbar("task-open",'data-id="'+esc(t.id)+'"',attachmentKind==="shots"?"截图":"文件")+'<div class="attach-label">'+esc(t.title)+' · 示例输出</div><div class="attachment-list">'+(entries.length?entries.slice(attachmentPage*3,attachmentPage*3+3).map(a=>btn("task-artifact",'data-id="'+esc(t.id)+'" data-value="'+esc(a.id)+'"',tiny(a.type==="shots"?"camera":"folder")+'<div class="desc"><strong>'+esc(a.name)+'</strong><small>'+esc(a.bytes===null?"原生 LVGL DEMO":a.bytes+" B")+'</small></div>'+tiny("right"),"attachment-row")).join(""):'<p style="text-align:center;margin-top:66px;color:#b9bdca">暂无示例附件</p>')+'</div><div class="attach-footer">'+btn("task-attach-prev",attachmentPage===0?"disabled":"",tiny("back"),"pill")+'<span style="align-self:center;font-size:14px">'+(attachmentPage+1)+' / '+pages+'</span>'+btn("task-attach-next",attachmentPage+1===pages?"disabled":"",tiny("right"),"pill")+'</div>');
 }
 function paintProgress(){if(typeof document==="undefined")return;document.querySelectorAll("[data-task-progress]").forEach(el=>{const t=get(el.dataset.taskProgress);if(t)el.style.width=t.progress+"%";});document.querySelectorAll("[data-approval-expiry]").forEach(el=>{const t=get(el.dataset.approvalExpiry);if(t?.approval)el.textContent=Math.max(0,Math.ceil((t.approval.expires-Date.now())/1000))+" 秒有效";});}
 function render(page,params={},Rio){
  if(!["tasks","task","approval","attachments"].includes(page))return false;
  currentRio=Rio;style();const id=params?.id||params?.taskId||selected;let t=get(id);if(t)selected=t.id;
  if(page==="tasks"||!t)Rio.view.innerHTML=drawList();
  else if(page==="task")Rio.view.innerHTML=drawDetail(t);
  else if(page==="approval")Rio.view.innerHTML=drawApproval(t);
  else {if(params?.kind==="shots"||params?.kind==="files")attachmentKind=params.kind;Rio.view.innerHTML=drawAttachments(t,params);}
  paintProgress();return true;
 }
 function action(name,payload={},Rio){
  if(!name.startsWith("task-"))return false;
  const id=payload.id||selected,val=payload.value,t=get(id),refresh=()=>Rio.render();
  try{switch(name){
   case "task-home":Rio.go("home");break;
   case "task-list":Rio.go("tasks");break;
   case "task-toggle":expanded=!expanded;refresh();break;
   case "task-demo":example();Rio.toast?.("已创建三个模拟任务");Rio.go("tasks");break;
   case "task-open":if(t){selected=id;Rio.go("task",{id});}break;
   case "task-review":if(t?.state==="waiting")Rio.go("approval",{id});break;
   case "task-prev":pageIndex=Math.max(0,pageIndex-1);refresh();break;
   case "task-next":pageIndex=Math.min(Math.max(0,Math.ceil(tasks.length/2)-1),pageIndex+1);refresh();break;
   case "task-pause":mutate(id,["running"],"paused");refresh();break;
   case "task-resume":mutate(id,["paused"],"running");refresh();break;
   case "task-cancel":mutate(id,["waiting","paused","running"],"cancelled");refresh();break;
   case "task-approve":if(approve(id,val)){Rio.toast?.("已确认本地模拟");Rio.go("task",{id});}else Rio.toast?.("确认已失效");break;
   case "task-reject":if(reject(id,val)){Rio.toast?.("已拒绝模拟操作");Rio.go("task",{id});}else Rio.toast?.("确认已失效");break;
   case "task-files":case "task-shots":attachmentKind=name==="task-shots"?"shots":"files";attachmentPage=0;Rio.go("attachments",{id,kind:attachmentKind});break;
   case "task-artifact":if(t?.artifacts.some(a=>a.id===val))Rio.go("attachments",{id,kind:attachmentKind,artifactId:val});break;
   case "task-attach-back":Rio.go("attachments",{id,kind:attachmentKind});break;
   case "task-attach-prev":attachmentPage=Math.max(0,attachmentPage-1);refresh();break;
   case "task-attach-next":attachmentPage++;refresh();break;
   default:return false;
  }}catch(e){Rio.toast?.(String(e.message||"模拟任务无法完成").slice(0,80));}
  return true;
 }
 function init(Rio){currentRio=Rio;style();ensureTimer();}
 window.RioTasks={init,render,action,create:spec=>create(spec),addSimulated,list,get:id=>{const t=get(id);return t?snapshot(t):null;},active,pause:id=>mutate(id,["running"],"paused"),resume:id=>mutate(id,["paused"],"running"),cancel:id=>mutate(id,["running","paused","waiting"],"cancelled"),approve,reject,example,setScreenshotAsset};
})();
