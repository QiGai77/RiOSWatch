/* RiOS browser simulator: ordinary watch apps, independent of gateway/model. */
(() => {
"use strict";
const apps=[
["controls","Control center","Quick controls","settings","#adc6f9"],["connect","RiOS Connect","PC and phone workspace","phone","#a2d9d1"],["files","Files","Resource explorer and previews","folder","#ffd17d"],["glance","Glance","Your day at a glance","layers","#a2d9d1"],["clock","Clock","Time and date","clock","#adc6f9"],["music","Music","Local playback","music","#f59a9e"],["calendar","Calendar","Month and date","calendar","#adc6f9"],["weather","Weather","Preview or unavailable","cloud","#a2d9d1"],["alarm","Alarm","Daily local time","bell","#ffd17d"],["timer","Timer","Countdown","timer","#ffd17d"],["stopwatch","Stopwatch","Elapsed time","clock","#adc6f9"],["settings","Settings","Sound and preferences","settings","#ffd17d"],["battery","Battery","Power status","battery","#aed8b0"],["world","World clock","UTC, Beijing, Tokyo","globe","#c9b9ef"],["notifications","Notifications","Local test messages","bell","#adc6f9"],["level","Level","Device motion","activity","#aed8b0"],["noise","Noise","Microphone level","volume","#f59a9e"],["camera","Camera","Pairing required","camera","#c9b9ef"],["calculator","Calculator","On-wrist arithmetic","calculator","#c9b9ef"],["flashlight","Flashlight","Screen light","sun","#ffd17d"],["phone-media","Phone media","Owner-authorized media","phone","#d5c6f6"],["host-notifications","Host notices","Owner-shared notices","bell","#adc6f9"],["workouts","Workout","Verified data only","activity","#aed8b0"],["mini-apps","Mini apps","Approved runtime","grid","#c9b9ef"],["wallet","Wallet","Authorized provider status","shield","#ffd17d"],["about","About","RiOS simulator","info","#a2d9d1"]];
const colors={blue:"#adc6f9",teal:"#a2d9d1",green:"#aed8b0",pink:"#f59a9e",yellow:"#ffd17d"};
const local={brightness:100,dnd:false,layout:"list",favorites:["files","timer","music","calendar"],laps:[],calc:"0",calcA:null,calcOp:null,calcFresh:true,volume:50,muted:false,alarmMinutes:420,alarmEnabled:false,lastAlarm:"",timerRemaining:300000,timerEnd:0,swElapsed:0,swStart:0,calendarDate:new Date(),location:"",weatherPreview:false,notifications:[],tracks:[],selection:-1,mediaGroup:"",repeat:false,sensor:null,sensorStream:null,sensorContext:null,sensorAnalyser:null,sensorMotion:null,level:null,noise:null,battery:null,ring:null,pendingRings:[],focus:-1};
let currentRio=null,previousPage="",initialized=false,nextNotification=1,lastAlarmSample=Date.now();
const player=new Audio();
player.preload="metadata";player.volume=.5;
const urls=new Set();
const fmtMs=(v,elapsed=false)=>{const s=Math.max(0,(elapsed?Math.floor:Math.ceil)(v/1000));return s>=3600?String(Math.floor(s/3600)).padStart(2,"0")+":"+String(Math.floor(s/60)%60).padStart(2,"0")+":"+String(s%60).padStart(2,"0"):String(Math.floor(s/60)).padStart(2,"0")+":"+String(s%60).padStart(2,"0")};
const fmtTime=(m)=>String(Math.floor(m/60)%24).padStart(2,"0")+":"+String(m%60).padStart(2,"0");
const isOwned=(p)=>p==="applications"||p==="music"||p==="playlists"||p.startsWith("app:");
const appId=(p)=>p==="music"||p==="playlists"?"music":p.slice(4);
const activePage=()=>currentRio?.state?.page||"";
const currentApp=()=>appId(activePage());
const reduceMotion=matchMedia("(prefers-reduced-motion: reduce)").matches;
const timerLeft=()=>local.timerEnd?Math.max(0,local.timerEnd-performance.now()):local.timerRemaining;
const swTime=()=>local.swElapsed+(local.swStart?performance.now()-local.swStart:0);
const settingsKey="rios.browser.watch.settings.v1";
function saveSettings(){try{localStorage.setItem(settingsKey,JSON.stringify({brightness:local.brightness,dnd:local.dnd,layout:local.layout,favorites:local.favorites,volume:local.volume,muted:local.muted,alarmMinutes:local.alarmMinutes,alarmEnabled:local.alarmEnabled,location:local.location,weatherPreview:local.weatherPreview}))}catch{}}
function init(Rio){
 currentRio=Rio;if(initialized)return;initialized=true;
 try{const s=JSON.parse(localStorage.getItem(settingsKey)||"{}");if(Number.isFinite(s.brightness))local.brightness=Math.max(25,Math.min(100,s.brightness));if(typeof s.dnd==="boolean")local.dnd=s.dnd;if(["list","grid"].includes(s.layout))local.layout=s.layout;if(Array.isArray(s.favorites))local.favorites=s.favorites.filter(id=>apps.some(a=>a[0]===id)).slice(0,4);if(Number.isInteger(s.volume)&&s.volume>=0&&s.volume<=100)local.volume=s.volume;if(typeof s.muted==="boolean")local.muted=s.muted;if(Number.isInteger(s.alarmMinutes)&&s.alarmMinutes>=0&&s.alarmMinutes<1440)local.alarmMinutes=s.alarmMinutes;if(typeof s.alarmEnabled==="boolean")local.alarmEnabled=s.alarmEnabled;if(typeof s.location==="string"&&s.location.trim().length&&s.location.length<=40)local.location=s.location;if(typeof s.weatherPreview==="boolean")local.weatherPreview=s.weatherPreview}catch{}
 player.volume=local.volume/100;player.muted=local.muted;applyDisplay();
 const st=document.createElement("style");st.textContent=`
 .rio-app-head{position:absolute;left:65px;right:65px;top:52px;text-align:center;font-size:31px;line-height:1.18;font-weight:650;letter-spacing:-.8px;color:#f6f3f8}
 .rio-app-clock{position:absolute;top:12px;left:120px;right:120px;text-align:center;font-size:19px;color:#a5a2aa;font-weight:500;font-variant-numeric:tabular-nums}
 .rio-app-back{position:absolute!important;top:65px;left:60px;width:54px;height:54px;border-radius:50%;background:#303136;color:#f6f3f8;border:0;display:grid;place-items:center;z-index:4}
 .rio-app-scroll{position:absolute;left:40px;right:40px;top:119px;bottom:0;overflow:auto;padding:8px 0 100px;scrollbar-width:none;overscroll-behavior:contain;touch-action:pan-y}
 .rio-app-scroll::-webkit-scrollbar{display:none}
 .rio-app-list{display:flex;flex-direction:column;gap:9px}
 .rio-app-row{display:flex;align-items:center;gap:15px;text-align:left;width:100%;min-height:85px;border:0;border-radius:42px;padding:13px 18px;background:#303136;color:#f6f3f8;font:inherit;cursor:pointer}
 .rio-app-row:active,.rio-app-button:active{filter:brightness(1.22)}
 .rio-app-row:focus-visible,.rio-app-button:focus-visible{outline:3px solid #adc6f9;outline-offset:-3px}
 .rio-app-row.rio-app-focused{box-shadow:inset 0 0 0 2px #adc6f9}
 .rio-app-row-copy{display:flex;flex-direction:column;gap:4px;min-width:0;flex:1}
 .rio-app-row-copy strong{font-size:24px;font-weight:570;line-height:1.16;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
 .rio-app-row-copy small{font-size:18px;color:#a5a2aa;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;line-height:1.15}
 .rio-app-icon{height:58px;width:58px;border-radius:50%;display:grid;place-items:center;flex-shrink:0;color:#192329}
 .rio-app-body{position:absolute;top:122px;left:48px;right:48px;bottom:45px;text-align:center;display:flex;flex-direction:column;align-items:center;gap:12px}
 .rio-app-big{font-size:80px;font-weight:750;line-height:1.05;letter-spacing:-4px;font-variant-numeric:tabular-nums;color:#f6f3f8;white-space:nowrap;margin-top:19px}
 .rio-app-big.compact{font-size:64px;letter-spacing:-3px}
 .rio-app-note{font-size:18px;line-height:1.35;color:#a5a2aa;max-width:320px;overflow-wrap:anywhere}
 .rio-app-label{font-size:24px;color:#f6f3f8;line-height:1.2;max-width:330px;overflow-wrap:anywhere}
 .rio-app-buttons{display:flex;align-items:center;justify-content:center;gap:10px;margin-top:5px}
 .rio-app-button{border:0;border-radius:30px;min-height:56px;padding:11px 19px;font-family:inherit;font-weight:600;font-size:22px;line-height:1.16;background:#303136;color:#f6f3f8;cursor:pointer;display:inline-flex;align-items:center;justify-content:center;gap:6px}
 .rio-app-button.primary{background:#adc6f9;color:#112a4b}.rio-app-button[disabled]{opacity:.38;cursor:default}
 .rio-app-button.icon{min-width:66px;padding:10px}
 .rio-app-input{border:1px solid #54555b;border-radius:22px;background:#25262b;color:#f6f3f8;padding:13px 16px;font:inherit;font-size:21px;width:260px;max-width:100%;outline:none}
 .rio-app-input:focus{border-color:#adc6f9}
 .rio-app-card{border-radius:28px;background:#303136;color:#f6f3f8;padding:14px 17px;text-align:left;width:100%;box-sizing:border-box}
 .rio-app-card strong{font-size:23px;font-weight:600}
 .rio-app-card p{font-size:17px;color:#a5a2aa;margin:7px 0;line-height:1.35;overflow-wrap:anywhere}
 .rio-app-card .rio-app-button{min-height:44px;font-size:18px;padding:8px 15px}
 .rio-app-cal-grid{display:grid;grid-template-columns:repeat(7,1fr);gap:3px;width:100%;font-size:18px;line-height:1.17;color:#f6f3f8}
 .rio-app-cal-grid span{padding:7px 2px;border-radius:16px}.rio-app-cal-grid .today{background:#adc6f9;color:#112a4b;font-weight:700}
 .rio-app-cal-grid .dayname{color:#a5a2aa;font-size:15px;padding:5px 0}
 .rio-app-media{position:absolute;top:122px;left:55px;right:55px;bottom:30px;text-align:center;display:flex;align-items:center;flex-direction:column;gap:7px}
 .rio-app-track{max-width:100%;font-size:24px;font-weight:600;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
 .rio-app-media input[type=range]{width:260px;accent-color:#adc6f9}
 .rio-app-level{height:93px;width:93px;position:relative;border:2px solid #aed8b0;border-radius:50%;margin-top:10px;display:grid;place-items:center}
 .rio-app-level::before,.rio-app-level::after{content:"";position:absolute;background:rgba(174,216,176,.4)}
 .rio-app-level::before{width:1px;height:75%}.rio-app-level::after{height:1px;width:75%}
 .rio-app-dot{width:21px;height:21px;border-radius:50%;background:#aed8b0;position:absolute}
 .rio-app-ring{position:absolute;inset:7px;border-radius:50%;pointer-events:none;mask:radial-gradient(transparent 68%,#000 69%);background:conic-gradient(#aed8b0 var(--pct),#27292e 0)}
 .rio-app-ringing{position:absolute;inset:0;background:#000;z-index:30;display:flex;align-items:center;justify-content:center;flex-direction:column;gap:20px;text-align:center;color:#ffd17d}
 .rio-app-ringing strong{font-size:38px;max-width:330px}.rio-app-ringing span{font-size:20px;color:#a5a2aa}
 .rio-app-media input[type=file]{display:none}
 .rio-media-v3{top:110px;gap:4px;bottom:18px}
 .rio-media-cover,.rio-media-disc{width:87px;height:87px;border-radius:28px;object-fit:cover;flex-shrink:0;background:#403653}
 .rio-media-disc{display:grid;place-items:center;color:#e4d2ff;box-shadow:inset 0 0 30px #c2ade630}
 .rio-media-v3 .rio-app-track{font-size:22px}.rio-media-v3 .rio-app-buttons{gap:7px}
 .rio-media-v3 .rio-app-button{min-height:39px;font-size:16px;padding:6px 10px}
 .rio-media-v3 .rio-app-button.icon{width:56px;height:45px}
 .rio-media-v3 input.rio-media-seek{width:240px;accent-color:#d5c6f6}
 
 `;document.head.append(st);
 ["play","pause","ended","loadedmetadata","error"].forEach(ev=>player.addEventListener(ev,()=>{if(ev==="ended"){const next=mediaNext(1);if(next>=0)selectTrack(next,true);else{player.pause();player.currentTime=0;}}else if(ev==="error")currentRio?.toast("This local file could not be played.");syncMusic();if(isOwned(activePage())&&currentApp()==="music")currentRio?.render()}));
 ["timeupdate","durationchange","seeked"].forEach(ev=>player.addEventListener(ev,()=>syncMusic()));
 if(navigator.mediaSession){for(const [name,fn] of Object.entries({play:()=>player.play().catch(()=>{}),pause:()=>player.pause(),previoustrack:()=>selectTrack(mediaNext(-1),!player.paused),nexttrack:()=>selectTrack(mediaNext(1),!player.paused),seekto:e=>{if(Number.isFinite(e.seekTime)&&Number.isFinite(player.duration))player.currentTime=Math.max(0,Math.min(player.duration,e.seekTime))}})){try{navigator.mediaSession.setActionHandler(name,fn)}catch{}}}
 window.addEventListener("beforeunload",()=>{player.pause();stopSensor();urls.forEach(URL.revokeObjectURL)});
}
function icon(Rio,n,size=24){return Rio.icon(n,size)||""}
function header(Rio,name,back="applications"){return '<div class="rio-app-clock" data-app-live="clock">'+Rio.esc(Rio.clock().time)+'</div><div class="rio-app-demo">DEMO</div><div class="rio-app-head">'+Rio.esc(name)+'</div><button class="rio-app-back" data-go="'+back+'" aria-label="Back">'+icon(Rio,back==="home"?"home":"chevron-left",26)+'</button>'}
function button(Rio,text,action,value="",primary=false,extra=""){return '<button class="rio-app-button '+(primary?"primary ":"")+extra+'" data-action="'+action+'"'+(action==="app-layout"?' aria-label="Switch app layout"':action==="app-launch-pref"?' aria-label="Edit favorite apps"':"")+' data-value="'+Rio.esc(String(value))+'">'+text+'</button>'}
function buttons(...b){return '<div class="rio-app-buttons">'+b.join("")+'</div>'}
function big(text,accent="",id="",compact=false){return '<div class="rio-app-big '+(compact?"compact":"")+'" '+(accent?'style="color:'+accent+'"':"")+(id?' data-app-live="'+id+'"':"")+'>'+text+'</div>'}
function note(text,id=""){return '<div class="rio-app-note"'+(id?' data-app-live="'+id+'"':"")+'>'+text+'</div>'}
function label(text,id=""){return '<div class="rio-app-label"'+(id?' data-app-live="'+id+'"':"")+'>'+text+'</div>'}
function body(...items){return '<div class="rio-app-body">'+items.join("")+'</div>'}
function scroll(html){return '<div class="rio-app-scroll"><div class="rio-app-list">'+html+'</div></div>'}
function applyDisplay(){document.documentElement.style.setProperty("--rio-screen-brightness",String(local.brightness/100));}
function orderedApps(){return [...apps].sort((a,b)=>{const x=local.favorites.indexOf(a[0]),y=local.favorites.indexOf(b[0]);return (x<0?99:x)-(y<0?99:y)})}
function gallery(Rio){const list=orderedApps();return header(Rio,"Applications","home")+scroll('<div class="rio-launch-head"><span>'+ (local.layout==="grid"?"Grid":"List")+' view</span>'+button(Rio,icon(Rio,local.layout==="grid"?"layers":"grid",22),"app-layout",0,false,"icon")+button(Rio,icon(Rio,"settings",22),"app-launch-pref",0,false,"icon")+'</div><div class="'+(local.layout==="grid"?"rio-launch-grid":"rio-app-list")+'">'+list.map(([id,name,hint,ico,col],i)=>'<button data-action="app-open" data-id="'+id+'" class="rio-app-row '+(i===local.focus?"rio-app-focused":"")+'"><span class="rio-app-icon" style="background:'+col+'">'+icon(Rio,ico,30)+'</span><span class="rio-app-row-copy"><strong>'+name+'</strong><small>'+hint+'</small></span></button>').join("")+'</div>')}
function controlTile(Rio,name,ico,status,act,on=false){return '<button class="rio-control-tile '+(on?"on":"")+'" data-action="'+act+'">'+icon(Rio,ico,28)+'<strong>'+name+'</strong><small>'+status+'</small></button>'}
function controlCenter(Rio){return header(Rio,"Controls","home")+scroll('<div class="rio-control-grid">'+controlTile(Rio,"Sound",local.muted?"volume-x":"volume",local.muted?"Muted":"On","app-mute",!local.muted)+controlTile(Rio,"Focus","moon",local.dnd?"On":"Off","app-dnd",local.dnd)+controlTile(Rio,"Network","wifi",navigator.onLine?"Browser online":"Offline","app-network",navigator.onLine)+controlTile(Rio,"Devices","phone","Connect","app-pair")+'</div><div class="rio-control-slider"><span>'+icon(Rio,"sun",24)+' Brightness <b>'+local.brightness+'%</b></span><input aria-label="Brightness" data-rio-slider="brightness" type="range" min="25" max="100" step="5" value="'+local.brightness+'"></div><div class="rio-control-slider"><span>'+icon(Rio,"volume",24)+' Volume <b>'+local.volume+'%</b></span><input aria-label="Volume" data-rio-slider="volume" type="range" min="0" max="100" step="5" value="'+local.volume+'"></div><div class="rio-glance-row" data-role="settings"><button data-go="app:settings" class="rio-app-button">Settings</button><button data-go="app:flashlight" class="rio-app-button">Light</button></div>')}
function glanceTile(Rio,ico,title,value,sub,route,col){return '<button class="rio-glance-tile" data-go="'+route+'" style="--tile-accent:'+col+'"><div class="rio-glance-label">'+icon(Rio,ico,22)+'<span>'+title+'</span></div><strong>'+value+'</strong><small>'+sub+'</small></button>'}
function glance(Rio){const tasks=window.RioTasks?.active?.()||0,unread=local.notifications.filter(n=>!n.read).length,t=local.tracks[local.selection];return header(Rio,"Glance","home")+scroll('<div class="rio-glance-date">'+Rio.esc(Rio.clock().date)+'</div>'+glanceTile(Rio,"layers","Agent",'<span data-app-live="task-count">'+(tasks?tasks+" active":"All clear")+'</span>',"Open task center","tasks",colors.blue)+(local.timerEnd?glanceTile(Rio,"timer","Timer",'<span data-app-live="timer">'+fmtMs(timerLeft())+'</span>',"Counting down","app:timer",colors.yellow):"")+glanceTile(Rio,"bell","Next alarm",local.alarmEnabled?fmtTime(local.alarmMinutes):"Off","Daily alarm","app:alarm",colors.yellow)+glanceTile(Rio,"music","Music",Rio.esc(t?.name||"No track"),player.paused?"Paused / local files":"Playing","music",colors.pink)+glanceTile(Rio,"bell","Notifications",unread+" unread","Local notices","app:notifications",colors.teal)+glanceTile(Rio,"battery","Battery",local.battery?Math.round(local.battery.level*100)+"%":"--%","Browser device only","app:battery",colors.green))}
function calculator(Rio){return header(Rio,"Calculator")+body('<div class="rio-calc-display">'+Rio.esc(local.calc)+'</div><div class="rio-calc-grid">'+["C","±","%","÷","7","8","9","×","4","5","6","−","1","2","3","+","0",".","⌫","="].map(k=>'<button class="'+("÷×−+=".includes(k)?"accent":"")+'" data-action="app-calc" data-value="'+k+'">'+k+'</button>').join("")+'</div>')}
function calcKey(k){let n=Number(local.calc),op=local.calcOp;function run(){if(local.calcA===null||!op)return n;return op==="+"?local.calcA+n:op==="−"?local.calcA-n:op==="×"?local.calcA*n:n===0?NaN:local.calcA/n;}function show(v){local.calc=Number.isFinite(v)?String(Number(v.toPrecision(10))):"Error";}
 if(k==="C"){local.calc="0";local.calcA=null;local.calcOp=null;local.calcFresh=true;return}
 if(k==="±"){show(-n);return}if(k==="%"){show(n/100);return}if(k==="⌫"){local.calc=local.calc.slice(0,-1)||"0";return}
 if("÷×−+=".includes(k)){if(!local.calcFresh&&op){show(run());n=Number(local.calc)}local.calcA=k==="="?null:n;local.calcOp=k==="="?null:k;local.calcFresh=true;return}
 if(local.calcFresh||local.calc==="Error"){local.calc=k==="."?"0.":k;local.calcFresh=false;}else if(k==="."?!local.calc.includes("."):local.calc.length<12){local.calc=local.calc==="0"&&k!=="."?k:local.calc+k;}}
function calendar(Rio){
 const d=local.calendarDate,y=d.getFullYear(),m=d.getMonth(),first=new Date(y,m,1),days=new Date(y,m+1,0).getDate(),today=new Date(),cells=["S","M","T","W","T","F","S"].map(x=>'<span class="dayname">'+x+'</span>');
 for(let i=0;i<first.getDay();i++)cells.push("<span></span>");for(let i=1;i<=days;i++)cells.push('<span class="'+(i===today.getDate()&&m===today.getMonth()&&y===today.getFullYear()?"today":"")+'">'+i+'</span>');
 return header(Rio,"Calendar")+body(buttons(button(Rio,icon(Rio,"chevron-left"),"app-month",-1,false,"icon"),label(new Intl.DateTimeFormat("en",{month:"short",year:"numeric"}).format(d)),button(Rio,icon(Rio,"chevron-right"),"app-month",1,false,"icon")),'<div class="rio-app-cal-grid">'+cells.join("")+'</div>');
}
function weather(Rio){
 const from=Rio.state.weather||{};const live=from.status==="available"&&Number.isFinite(from.current?.temperature_c)&&Date.now()/1000-from.fetched_at<=3600;
 const failed=!!from.reason||from.status==="stale"||(from.status==="available"&&!live),preview=local.weatherPreview&&!failed&&!live;
 const temp=live?Number(from.current.temperature_c).toFixed(1):preview?"18":"--",location=live||from.location?from.location:preview?"Example city":"Select location";
 const status=live?Rio.esc(from.current.description||"Weather")+" · °C · Open-Meteo":failed?(from.reason==='loading'||from.reason==='searching'?"Requesting weather…":"No current data · retry required"):preview?"Illustrative preview · not live":"No current weather data";
 return header(Rio,"Weather").replace(">DEMO</div>",live?">LIVE WEATHER</div>":preview?">DEMO</div>":">NO DATA</div>")+body(big(temp,colors.teal),label(Rio.esc(location)),note(status)+(live?note("Humidity "+Math.round(from.current.humidity_pct)+"% · Wind "+Math.round(from.current.wind_kmh)+" km/h"):""),buttons(button(Rio,"Location","app-location"),button(Rio,"Refresh","weather-refresh")),button(Rio,"Clear","weather-clear"));
}
function music(Rio,playlist){
 const h=(name,back)=>header(Rio,name,back).replace(">DEMO</div>",">LOCAL MEDIA</div>");
 const groups=[...new Set(local.tracks.map(t=>t.group).filter(Boolean))];
 if(playlist)return h("Playlist","music")+scroll('<div class="rio-app-card">'+label("Local playlists")+buttons(button(Rio,"All","media-group","",!local.mediaGroup),button(Rio,"New group","media-new-group"))+groups.map(g=>button(Rio,Rio.esc(g),"media-group",g,g===local.mediaGroup)).join("")+'</div>'+(local.tracks.length?local.tracks.map((t,i)=>!local.mediaGroup||t.group===local.mediaGroup?'<button class="rio-app-row" data-action="app-track" data-value="'+i+'"><span class="rio-app-icon" style="background:#d5c6f6">'+icon(Rio,"music",28)+'</span><span class="rio-app-row-copy"><strong>'+Rio.esc(t.title||t.name)+'</strong><small>'+Rio.esc(t.artist||t.album||"Local audio file")+'</small></span></button>':"").join(""):'<div class="rio-app-card">'+note("No files selected")+'</div>')+button(Rio,"Add audio files","app-add-audio",0,true)+button(Rio,"Clear local library","media-clear"));
 const t=local.tracks[local.selection],duration=Number.isFinite(player.duration)&&player.duration>0?fmtMs(player.duration*1000):"--:--";
 const cover=t?.cover?'<img class="rio-media-cover" alt="Selected cover" src="'+Rio.esc(t.cover)+'">':'<span class="rio-media-disc">'+icon(Rio,"music",36)+'</span>';
 return h("Music")+'<div class="rio-app-media rio-media-v3">'+cover+'<div class="rio-app-track">'+Rio.esc(t?.title||t?.name||"No track")+'</div>'+note(t?Rio.esc([t.artist,t.album].filter(Boolean).join(" · ")||"Local audio file"):"Choose your own audio files")+'<input class="rio-media-seek" aria-label="Seek playback" type="range" data-media-seek min="0" max="'+(Number.isFinite(player.duration)?player.duration:0)+'" step=".1" value="'+player.currentTime+'" '+(!t||!Number.isFinite(player.duration)?"disabled":"")+'><div class="rio-app-note"><span data-app-live="music-position">'+fmtMs(player.currentTime*1000,true)+'</span> / '+duration+'</div>'+buttons(button(Rio,icon(Rio,"skip-back",26),"app-prev","",false,"icon"),button(Rio,icon(Rio,player.paused?"play":"pause",29),"app-play","",true,"icon"),button(Rio,icon(Rio,"skip-forward",26),"app-next","",false,"icon"))+buttons(button(Rio,"Playlist","app-playlist"),button(Rio,"Lyrics","media-lyrics"),button(Rio,"More","media-more"))+'</div>';
}

function notifications(Rio){const count=local.notifications.filter(n=>!n.read).length;return header(Rio,"Notifications")+scroll('<div class="rio-app-card">'+label(count+" unread")+note("Local test notifications only")+button(Rio,"Add test","app-notification-add",0,true)+'</div>'+local.notifications.map(n=>'<div class="rio-app-card"><strong>'+Rio.esc(n.title)+'</strong><p>'+Rio.esc(n.body)+'</p><p>'+Rio.esc(n.time)+'</p>'+(!n.read?button(Rio,"Mark read","app-notification-read",n.id):note("Read"))+'</div>').join(""))}
function battery(Rio){
 const d=local.battery,b=d?Math.round(d.level*100):null;
 return '<div class="rio-app-ring" style="--pct:'+(b===null?0:b)+'%"></div>'+header(Rio,"Battery")+body(big(b===null?"--%":b+"%",colors.green,"battery"),label(d?(d.charging?"Charging":"Not charging"):"Not connected","battery-charging"),note(d?"Browser device battery, not watch hardware":"Browser battery API unavailable"));
}
function level(Rio){const n=local.level,valid=n!==null;return header(Rio,"Level")+body('<div class="rio-app-level"><span class="rio-app-dot" data-app-live="level-dot"></span></div>',label(valid?n.toFixed(1)+"°":"--°","level"),note(valid?"Tilt from screen-up · device motion":"No device motion yet","level-note"),button(Rio,valid||local.sensorMotion?"Stop motion":"Enable motion","app-level",0,true))}
function noise(Rio){return header(Rio,"Noise")+body(big(local.noise===null?"--":local.noise.toFixed(1),colors.pink,"noise"),label("dBFS"),note("Digital microphone level, not sound pressure"),button(Rio,local.sensorStream?"Stop microphone":"Enable microphone","app-noise",0,true))}
function world(Rio){return header(Rio,"World clock")+scroll([["UTC","UTC"],["Beijing · UTC+8","Asia/Shanghai"],["Tokyo · UTC+9","Asia/Tokyo"]].map(([name,tz])=>'<div class="rio-app-card"><strong>'+name+'</strong><div style="color:#adc6f9;font-size:34px;font-weight:650;margin-top:4px" data-world="'+tz+'">'+new Intl.DateTimeFormat("en-GB",{timeZone:tz,hour:"2-digit",minute:"2-digit",hour12:false}).format(new Date())+'</div></div>').join(""))}
function render(page,params,Rio){
 init(Rio);const actual=window.RioLocal?.render?.(page,params,Rio);if(typeof actual==="string"){if(previousPage!==page)stopSensor();previousPage=page;return actual}const explorer=window.RioExplorer?.render?.(page,params,Rio);if(typeof explorer==="string"){if(previousPage!==page)stopSensor();previousPage=page;return explorer}if(!isOwned(page)){if(isOwned(previousPage))stopSensor();previousPage=page;return false;}if(previousPage!==page){stopSensor();previousPage=page;if(page==="applications")local.focus=-1;}
 const id=appId(page),head=header(Rio,apps.find(x=>x[0]===id)?.[1]||"RiOS");
 let html="";
 if(page==="applications")html=gallery(Rio);
 else switch(id){
 case "controls":html=controlCenter(Rio);break;
 case "connect":html=head+body('<span class="rio-app-icon" style="background:#adc6f9;width:90px;height:90px">'+icon(Rio,"phone",48)+'</span>',label("RiOS Connect"),note("Open your owner-authorized PC companion. Local terminal and device controls."),buttons(button(Rio,"Connect","app-pair",0,true),button(Rio,"Local tasks","local-open")));break;
 case "glance":html=glance(Rio);if(!local.battery&&navigator.getBattery&&!batteryRequested){batteryRequested=true;navigator.getBattery().then(b=>{local.battery=b;if(currentApp()==="glance")Rio.render()}).catch(()=>{})}break;
 case "calculator":html=calculator(Rio);break;
 case "flashlight":html='<div class="rio-screen-light"><button class="rio-app-button" data-go="app:controls">Turn off</button></div>';break;
 case "clock":html=head+body(big(Rio.esc(Rio.clock().time),colors.blue,"clock"),label(Rio.esc(Rio.clock().date),"date"),buttons(button(Rio,"RiOS","app-home",0,true)));break;
 case "calendar":html=calendar(Rio);break;
 case "weather":html=weather(Rio);break;
 case "alarm":html=head+body(big(fmtTime(local.alarmMinutes),colors.yellow),note(local.alarmEnabled?"Every day · On":"Every day · Off"),buttons(button(Rio,icon(Rio,"minus"),"app-alarm",-5,false,"icon"),button(Rio,icon(Rio,"plus"),"app-alarm",5,false,"icon")),buttons(button(Rio,local.alarmEnabled?"Disable":"Enable","app-alarm-toggle",0,true)));break;
 case "timer":html=head+body(big(fmtMs(timerLeft()),"","timer",timerLeft()>=3600000),note(local.timerEnd?"Counting down":"Adjust countdown"),buttons(button(Rio,icon(Rio,"minus"),"app-timer-adjust",-60,false,"icon"),button(Rio,icon(Rio,"plus"),"app-timer-adjust",60,false,"icon")),buttons(button(Rio,local.timerEnd?"Pause":"Start","app-timer-toggle",0,true),button(Rio,"Reset","app-timer-reset")),!local.timerEnd?'<button class="rio-timer-presets" data-action="app-timer-presets">Presets</button>':"");break;
 case "stopwatch":html=head+body(big(fmtMs(swTime(),true),colors.blue,"stopwatch",swTime()>=3600000),note(local.swStart?"Running":"Elapsed time"),buttons(button(Rio,local.swStart?"Pause":"Start","app-sw-toggle",0,true),button(Rio,local.swStart?"Lap":"Reset",local.swStart?"app-sw-lap":"app-sw-reset")),local.laps.length?'<button class="rio-timer-presets" data-action="app-sw-laps">Laps · '+local.laps.length+'</button>':"");break;
 case "settings":html=head+scroll('<button class="rio-app-row" data-go="app:controls"><span class="rio-app-icon" style="background:#adc6f9">'+icon(Rio,"settings",28)+'</span><span class="rio-app-row-copy"><strong>Quick controls</strong><small>Display and sound</small></span></button><button class="rio-app-row" data-action="app-launch-pref"><span class="rio-app-icon" style="background:#a2d9d1">'+icon(Rio,"grid",28)+'</span><span class="rio-app-row-copy"><strong>Launcher</strong><small>Favorites and layout</small></span></button><button class="rio-app-row" data-go="settings"><span class="rio-app-icon" style="background:#c9b9ef">'+icon(Rio,"message",28)+'</span><span class="rio-app-row-copy"><strong>RIO AI</strong><small>API connection</small></span></button><button class="rio-app-row" data-go="app:about"><span class="rio-app-icon" style="background:#ffd17d">'+icon(Rio,"info",28)+'</span><span class="rio-app-row-copy"><strong>About</strong><small>Simulator information</small></span></button>');break;
 case "music":html=music(Rio,page==="playlists");break;
 case "phone-media":case "host-notifications":case "workouts":case "mini-apps":case "wallet":html=window.RioHostDaily.render(Rio,page);break;
 case "notifications":html=notifications(Rio);break;
 case "battery":html=battery(Rio);if(!local.battery&&navigator.getBattery&&!batteryRequested){batteryRequested=true;navigator.getBattery().then(b=>{local.battery=b;if(currentApp()==="battery")Rio.render()}).catch(()=>{})}break;
 case "world":html=world(Rio);break;
 case "level":html=level(Rio);break;
 case "noise":html=noise(Rio);break;
 case "camera":html=head+body(label("Phone not paired"),note("Remote camera shutter requires a connected phone. No camera accessed."));break;
 default:html=head+body(label("RiOS Watch 0.2.1"),note("466 × 466 browser simulator"),note("Local interactions work. Hardware and remote task previews are explicitly simulated."));break;
 }
 Rio.view.innerHTML=html;updateLive(Rio);return true;
}
let batteryRequested=false;
function liveText(Rio,key,value){Rio.view.querySelectorAll('[data-app-live="'+key+'"]').forEach(n=>{if(n.textContent!==String(value))n.textContent=String(value)})}
function updateLive(Rio){if(!isOwned(activePage()))return;const c=Rio.clock();const num=window.RioTasks?.active?.()||0;liveText(Rio,"task-count",num?num+" active":"All clear");liveText(Rio,"clock",c.time);liveText(Rio,"date",c.date);liveText(Rio,"timer",fmtMs(timerLeft()));liveText(Rio,"stopwatch",fmtMs(swTime(),true));liveText(Rio,"volume",local.muted?"Muted":local.volume+"%");liveText(Rio,"music-position",fmtMs(player.currentTime*1000,true));if(local.battery){liveText(Rio,"battery",Math.round(local.battery.level*100)+"%");liveText(Rio,"battery-charging",local.battery.charging?"Charging":"Not charging");Rio.view.querySelector(".rio-app-ring")?.style.setProperty("--pct",Math.round(local.battery.level*100)+"%")}Rio.view.querySelectorAll("[data-world]").forEach(n=>n.textContent=new Intl.DateTimeFormat("en-GB",{timeZone:n.dataset.world,hour:"2-digit",minute:"2-digit",hour12:false}).format(new Date()));
 if(currentApp()==="level"){liveText(Rio,"level",local.level===null?"--°":local.level.toFixed(1)+"°");liveText(Rio,"level-note",local.level===null?"No valid gravity vector":"Tilt from screen-up · device motion");const dot=Rio.view.querySelector('[data-app-live="level-dot"]');if(dot&&local.sensor&&local.level!==null)dot.style.transform="translate("+Math.round(local.sensor.x*32)+"px,"+Math.round(local.sensor.y*32)+"px)";}
 if(currentApp()==="noise"&&local.sensorAnalyser){const samples=new Float32Array(local.sensorAnalyser.fftSize);local.sensorAnalyser.getFloatTimeDomainData(samples);const rms=Math.sqrt(samples.reduce((s,v)=>s+v*v,0)/samples.length);local.noise=Math.max(-160,Math.min(0,20*Math.log10(Math.max(1e-8,rms))));liveText(Rio,"noise",local.noise.toFixed(1));}
}
function mediaNext(delta){return window.RioMediaLocal.nextIndex(local.tracks,local.selection,local.mediaGroup,delta,local.repeat)}
function syncMusic(){if(!currentRio)return;const t=local.tracks[local.selection],duration=Number.isFinite(player.duration)&&player.duration>0?player.duration:null;
 currentRio.state.music={...currentRio.state.music,title:t?.title||t?.name||"",track:t?.title||t?.name||"",artist:t?.artist||"",album:t?.album||"",playing:!player.paused&&!!t,volume:local.volume,source:"local file",positionMs:t?Math.floor(player.currentTime*1000):null,durationMs:duration?Math.floor(duration*1000):null};
 try{if(navigator.mediaSession){navigator.mediaSession.playbackState=t?(player.paused?"paused":"playing"):"none";if(t&&duration)navigator.mediaSession.setPositionState({duration,playbackRate:player.playbackRate,position:Math.min(duration,Math.max(0,player.currentTime))})}}catch{}
 const seek=currentRio.view.querySelector("[data-media-seek]");if(seek&&document.activeElement!==seek){seek.max=duration||0;seek.value=player.currentTime;seek.disabled=!duration}const lyric=document.querySelector("[data-media-current-lyric]");if(lyric)lyric.textContent=window.RioMediaLocal.lineAt(t?.lyrics,player.currentTime)||"No timed lyric at this position";
}
function selectTrack(i,play=false){if(i<0||i>=local.tracks.length)return false;local.selection=i;player.src=local.tracks[i].url;player.load();updateSessionMetadata();if(play)player.play().catch(()=>currentRio?.toast("Playback failed; choose a supported audio file."));syncMusic();return true}
function updateSessionMetadata(){const t=local.tracks[local.selection];try{if(navigator.mediaSession) navigator.mediaSession.metadata=t?new MediaMetadata({title:t.title||t.name,artist:t.artist||"",album:t.album||"",...(t.cover?{artwork:[{src:t.cover}]}:{})}):null}catch{}}
function addAudio(Rio){const input=document.createElement("input");input.type="file";input.accept="audio/*";input.multiple=true;input.addEventListener("change",()=>{for(const file of [...input.files].slice(0,Math.max(0,50-local.tracks.length))){if(file.size>128*1024*1024||(!file.type.startsWith("audio/")&&!/\.(mp3|wav|ogg|m4a|aac|flac)$/i.test(file.name)))continue;const url=URL.createObjectURL(file);urls.add(url);local.tracks.push({url,name:file.name.slice(0,90),title:file.name.slice(0,90).replace(/\.[a-z0-9]+$/i,""),artist:"",album:"",group:local.mediaGroup})}if(local.selection<0&&local.tracks.length)selectTrack(0);Rio.go("playlists")});input.click()}
function clearMedia(){player.pause();player.removeAttribute("src");player.load();for(const t of local.tracks){for(const url of [t.url,t.cover])if(url){URL.revokeObjectURL(url);urls.delete(url)}}local.tracks=[];local.selection=-1;local.mediaGroup="";updateSessionMetadata();syncMusic()}
function pickMediaExtra(Rio,kind){const t=local.tracks[local.selection];if(!t){Rio.toast("Select a track first");return}const input=document.createElement("input");input.type="file";input.accept=kind==="lyrics"?".lrc,.txt,text/plain":"image/png,image/jpeg,image/webp";input.addEventListener("change",async()=>{const f=input.files[0];if(!f)return;try{if(kind==="lyrics"){if(f.size>65536)throw Error();t.lyrics=window.RioMediaLocal.lyrics(await f.text())}else{if(f.size>4*1024*1024||!["image/png","image/jpeg","image/webp"].includes(f.type))throw Error();if(t.cover){URL.revokeObjectURL(t.cover);urls.delete(t.cover)}t.cover=URL.createObjectURL(f);urls.add(t.cover);updateSessionMetadata()}Rio.closeModal();Rio.render();Rio.toast("Local media updated")}catch{Rio.toast("Unsupported or oversized file")}});input.click()}

function stopSensor(){if(local.sensorMotion){window.removeEventListener("devicemotion",local.sensorMotion);local.sensorMotion=null}local.sensor=null;local.level=null;if(local.sensorStream){local.sensorStream.getTracks().forEach(t=>t.stop());local.sensorStream=null}if(local.sensorContext){local.sensorContext.close().catch(()=>{});local.sensorContext=null}local.sensorAnalyser=null;local.noise=null}
async function motion(Rio){if(local.sensorMotion){stopSensor();Rio.render();return}if(!("DeviceMotionEvent" in window)){Rio.toast("Motion sensor unavailable");return}try{if(typeof DeviceMotionEvent.requestPermission==="function"&&await DeviceMotionEvent.requestPermission()!=="granted")throw Error();if(currentApp()!=="level")return;local.sensorMotion=(e)=>{const g=e.accelerationIncludingGravity;const [x,y,z]=[g?.x,g?.y,g?.z].map(v=>Number.isFinite(v)?v/9.80665:NaN);const n=Math.hypot(x,y,z);local.level=Number.isFinite(n)&&n>=.8&&n<=1.2?Math.acos(Math.min(1,Math.max(-1,z/n)))*180/Math.PI:null;local.sensor=local.level===null?null:{x,y,z};};window.addEventListener("devicemotion",local.sensorMotion);Rio.render()}catch{Rio.toast("Motion permission unavailable")}}
async function microphone(Rio){if(local.sensorStream){stopSensor();Rio.render();return}if(!navigator.mediaDevices?.getUserMedia){Rio.toast("Microphone unavailable");return}let stream;try{stream=await navigator.mediaDevices.getUserMedia({audio:true,video:false});if(currentApp()!=="noise"){stream.getTracks().forEach(t=>t.stop());return}const AudioCtx=window.AudioContext||window.webkitAudioContext;const ctx=new AudioCtx();local.sensorStream=stream;local.sensorContext=ctx;local.sensorAnalyser=ctx.createAnalyser();local.sensorAnalyser.fftSize=1024;ctx.createMediaStreamSource(stream).connect(local.sensorAnalyser);await ctx.resume();Rio.render()}catch{stream?.getTracks().forEach(t=>t.stop());stopSensor();Rio.toast("Microphone permission unavailable")}}
function addNotification(title="Test message",message="This notification was generated locally in the simulator."){local.notifications.unshift({id:nextNotification++,title:String(title).slice(0,80),body:String(message).slice(0,200),time:new Date().toLocaleTimeString(),read:false});local.notifications=local.notifications.slice(0,8);if(!local.dnd)currentRio?.toast(String(title).slice(0,80));if(currentApp()==="notifications")currentRio?.render()}
function ring(kind,Rio){if(local.ring){if(local.ring!==kind&&!local.pendingRings.includes(kind))local.pendingRings.push(kind);return;}local.ring=kind;Rio.toast(kind==="timer"?"Timer finished":"Daily alarm");showRing(Rio)}
function showRing(Rio){if(!local.ring||!Rio.view||Rio.view.querySelector(".rio-app-ringing"))return;const el=document.createElement("div");el.className="rio-app-ringing";el.innerHTML=icon(Rio,"bell",64)+"<strong>"+(local.ring==="timer"?"Time is up":"Alarm")+"</strong><span>Browser reminder</span>"+button(Rio,"Dismiss","app-dismiss",0,true);Rio.view.append(el)}
function tick(Rio){init(Rio);if(!["app:level","app:noise"].includes(activePage())&&(local.sensorMotion||local.sensorStream))stopSensor();const now=new Date(),nowMs=now.getTime();if(local.timerEnd&&timerLeft()<=0){local.timerEnd=0;local.timerRemaining=0;ring("timer",Rio);if(currentApp()==="timer")Rio.render()}if(local.alarmEnabled){const due=new Date(now);due.setHours(Math.floor(local.alarmMinutes/60),local.alarmMinutes%60,0,0);if(due.getTime()>nowMs)due.setDate(due.getDate()-1);const day=due.toLocaleDateString("en-CA"),dueMs=due.getTime();if(local.lastAlarm!==day&&dueMs>lastAlarmSample&&dueMs<=nowMs&&nowMs-dueMs<86400000){local.lastAlarm=day;ring("alarm",Rio)}}lastAlarmSample=Math.max(lastAlarmSample,nowMs);
 updateLive(Rio);showRing(Rio);}
function action(name,payload,Rio){
 init(Rio);const p=payload||{},v=Number(p.value),id=p.id||p.value,ap=currentApp(),owned=isOwned(activePage());let refresh=true;
 if(name==="app-dismiss"){local.ring=local.pendingRings.shift()||null;Rio.view.querySelector(".rio-app-ringing")?.remove();showRing(Rio);return true}
 if(name==="app-open"){const found=apps.find(a=>a[0]===id);if(found)Rio.go(id==="music"?"music":"app:"+id);return true}
 if(name==="app-home"){Rio.go("home");return true}
 if(name==="host-refresh"){window.RioLocal?.refreshDaily?.();return true}
 if(name==="app-playlist"){Rio.go("playlists");return true}
 if(name==="app-month"){local.calendarDate=new Date(local.calendarDate.getFullYear(),local.calendarDate.getMonth()+(v>0?1:-1),1)}
 else if(name==="app-alarm"){local.alarmMinutes=(local.alarmMinutes+(v>0?5:-5)+1440)%1440;lastAlarmSample=Date.now();saveSettings()}
 else if(name==="app-alarm-toggle"){local.alarmEnabled=!local.alarmEnabled;lastAlarmSample=Date.now();saveSettings()}
 else if(name==="app-timer-adjust"){if(!local.timerEnd)local.timerRemaining=Math.max(0,Math.min(5999000,local.timerRemaining+(v>0?60000:-60000)))}
 else if(name==="app-timer-toggle"){if(local.timerEnd){local.timerRemaining=timerLeft();local.timerEnd=0}else if(local.timerRemaining>0)local.timerEnd=performance.now()+local.timerRemaining}
 else if(name==="app-timer-reset"){local.timerEnd=0;local.timerRemaining=300000}
 else if(name==="app-sw-toggle"){if(local.swStart){local.swElapsed=swTime();local.swStart=0}else local.swStart=performance.now()}
 else if(name==="app-sw-reset"){local.swElapsed=0;local.swStart=0;local.laps=[]}
 else if(name==="app-volume"){local.volume=Math.max(0,Math.min(100,local.volume+(v>0?10:-10)));player.volume=local.volume/100;saveSettings();syncMusic()}
 else if(name==="app-dnd"){local.dnd=!local.dnd;saveSettings()}
 else if(name==="app-network"){Rio.toast(navigator.onLine?"Browser online; no physical watch Wi-Fi":"Browser offline");return true}
 else if(name==="app-pair"){let prev="http://127.0.0.1:8767/";try{prev=localStorage.getItem("rios.connect.endpoint")||prev}catch{}Rio.modal("RiOS Connect",'<p>在你的电脑上先运行 RiOS Connect Companion，再打开其控制页面。网页模拟器不保存或转发配对码。</p><label>伴侣地址<input class="rio-connect-address" name="endpoint" type="url" required maxlength="250" value="'+Rio.esc(prev)+'" placeholder="https://192.168.1.20:8767/"></label><p>本机可用 HTTP 127.0.0.1，其他私有局域网地址必须用可信 HTTPS。此入口只新开设备控制页，实际配对在伴侣完成。</p><button class="modal-button" type="submit">打开设备工作区</button>',data=>{try{const u=new URL(String(data.endpoint||"").trim());const h=u.hostname;const parts=h.split(".").map(Number);const ipv4=/^\d{1,3}(?:\.\d{1,3}){3}$/.test(h)&&parts.every(n=>n>=0&&n<=255);const loop=h==="localhost"||h==="127.0.0.1";const lan=ipv4&&(parts[0]===10||parts[0]===172&&parts[1]>=16&&parts[1]<=31||parts[0]===192&&parts[1]===168);if((!loop&&!lan)||!["http:","https:"].includes(u.protocol)||!loop&&u.protocol!=="https:"||u.username||u.password||u.search||u.hash||!["/","/connect"].includes(u.pathname))throw Error();try{localStorage.setItem("rios.connect.endpoint",u.href)}catch{}window.open(u.href,"_blank","noopener,noreferrer");Rio.closeModal();Rio.toast("已请求打开伴侣页面；请在新页面完成配对。")}catch{Rio.toast("请输入本机地址或私有局域网 HTTPS 地址")}});return true}
 else if(name==="app-layout"){local.layout=local.layout==="list"?"grid":"list";local.focus=-1;saveSettings()}
 else if(name==="app-launch-pref"){Rio.modal("Launcher preferences",'<p>Pin up to 4 apps at the top.</p>'+apps.map(a=>'<label class="rio-pref-label"><input type="checkbox" name="favorite" value="'+a[0]+'" '+(local.favorites.includes(a[0])?"checked":"")+'> '+a[1]+'</label>').join(""),(_,form)=>{local.favorites=[...form.querySelectorAll('input[name=favorite]:checked')].map(e=>e.value).slice(0,4);saveSettings();Rio.closeModal();Rio.render()});return true}
 else if(name==="app-timer-presets"){Rio.modal("Timer presets",'<select name="minutes" class="rio-app-input">'+[1,3,5,10,15,25,30,60].map(m=>'<option value="'+m+'">'+m+' min</option>').join("")+'</select>',data=>{if(!local.timerEnd){local.timerRemaining=Number(data.minutes)*60000}Rio.closeModal();Rio.render()});return true}
 else if(name==="app-sw-lap"){if(local.swStart&&local.laps.length<100)local.laps.push(swTime())}
 else if(name==="app-sw-laps"){Rio.modal("Stopwatch laps",local.laps.map((ms,i)=>'<div class="rio-pref-label">Lap '+(i+1)+' · '+fmtMs(ms-(local.laps[i-1]||0),true)+' · '+fmtMs(ms,true)+'</div>').join(""));return true}
 else if(name==="app-calc"){calcKey(String(p.value))}
 else if(name==="app-mute"){local.muted=!local.muted;player.muted=local.muted;saveSettings()}
 else if(name==="app-play"){if(local.selection<0){addAudio(Rio);return true}if(player.paused)player.play().catch(()=>Rio.toast("Unable to play this file"));else player.pause();syncMusic()}
 else if(name==="app-next"){selectTrack(mediaNext(1),!player.paused)}
 else if(name==="app-prev"){selectTrack(mediaNext(-1),!player.paused)}
 else if(name==="app-track"){if(Number.isInteger(v)&&selectTrack(v,true))Rio.go("music");return true}
 else if(name==="app-add-audio"){addAudio(Rio);return true}
 else if(name==="media-group"){local.mediaGroup=String(p.value||"").slice(0,60)}
 else if(name==="media-new-group"){Rio.modal("New playlist",'<label>Playlist name<input name="group" required maxlength="60"></label><p>New audio files are added to this local playlist.</p>',data=>{local.mediaGroup=String(data.group||"").trim().slice(0,60);Rio.closeModal();Rio.render()});return true}
 else if(name==="media-clear"){Rio.modal("Clear local media?",'<p>Release imported audio, artwork, lyrics and playlists from this page. Original files are not deleted.</p>',()=>{clearMedia();Rio.closeModal();Rio.render()});return true}
 else if(name==="media-more"){const t=local.tracks[local.selection];if(!t){addAudio(Rio);return true}Rio.modal("Local track",'<label>Title<input name="title" maxlength="120" value="'+Rio.esc(t.title)+'"></label><label>Artist<input name="artist" maxlength="120" value="'+Rio.esc(t.artist)+'"></label><label>Album<input name="album" maxlength="120" value="'+Rio.esc(t.album)+'"></label><label>Playlist<input name="group" maxlength="60" value="'+Rio.esc(t.group)+'"></label><button type="button" class="modal-button" data-action="media-cover">Choose album cover</button><button type="button" class="modal-button" data-action="media-lyric-import">Choose lyrics</button><button type="button" class="modal-button" data-action="media-repeat">'+(local.repeat?"Repeat playlist: on":"Repeat playlist: off")+'</button><button type="submit" class="modal-button">Save details</button>',data=>{Object.assign(t,window.RioMediaLocal.metadata(data,t.name));t.group=String(data.group||"").trim().slice(0,60);updateSessionMetadata();syncMusic();Rio.closeModal();Rio.render()});return true}
 else if(name==="media-cover"){pickMediaExtra(Rio,"cover");return true}
 else if(name==="media-lyric-import"){pickMediaExtra(Rio,"lyrics");return true}
 else if(name==="media-repeat"){local.repeat=!local.repeat;return action("media-more",{},Rio)}
 else if(name==="media-lyrics"){const t=local.tracks[local.selection];Rio.modal("Lyrics",'<p>Local user-provided lyrics only.</p><p data-media-current-lyric>'+Rio.esc(window.RioMediaLocal.lineAt(t?.lyrics,player.currentTime)||"No timed lyrics")+'</p><div style="max-height:220px;overflow:auto;white-space:pre-wrap">'+Rio.esc(t?.lyrics?.plain?.length?t.lyrics.plain.join("\n"):t?.lyrics?.timed?.map(x=>x.text).join("\n")||"No lyrics selected")+'</div><button class="modal-button" type="button" data-action="media-lyric-import">Import LRC / text</button>');return true}
 else if(name==="app-notification-add"){addNotification();return true}
 else if(name==="app-notification-read"){const n=local.notifications.find(n=>n.id===v);if(n)n.read=true}
 else if(name==="app-weather-toggle"){local.weatherPreview=!local.weatherPreview;saveSettings()}
 else if(name==="app-location"){window.RioWeather?.open(Rio);return true}
 else if(name==="app-level"){motion(Rio);return true}
 else if(name==="app-noise"){microphone(Rio);return true}
 else if(owned&&["crown","plus","minus","app-crown","app-plus","app-minus"].includes(name)){
   const direction=Number(p.direction)||0;const plus=name.endsWith("plus")||(name.endsWith("crown")&&direction>0),minus=name.endsWith("minus")||(name.endsWith("crown")&&direction<0);
   if(activePage()==="applications"){if(!plus&&!minus){if(local.focus>=0){const id=orderedApps()[local.focus][0];Rio.go(id==="music"?"music":"app:"+id)}else Rio.go("home");return true}local.focus=Math.min(apps.length-1,Math.max(0,local.focus+(plus?1:-1)));Rio.view.querySelectorAll(".rio-app-row").forEach((e,i)=>e.classList.toggle("rio-app-focused",i===local.focus));Rio.view.querySelector(".rio-app-focused")?.scrollIntoView({block:"center",behavior:reduceMotion?"auto":"smooth"});return true}
   if(!plus&&!minus){Rio.go(["controls","glance"].includes(ap)?"home":ap==="music"&&activePage()==="playlists"?"music":"applications");return true}
   if(ap==="timer")return action("app-timer-adjust",{value:plus?60:-60},Rio);if(ap==="alarm")return action("app-alarm",{value:plus?5:-5},Rio);if(ap==="settings"||ap==="controls"||ap==="music")return action("app-volume",{value:plus?10:-10},Rio);if(name.endsWith("crown"))Rio.view.querySelector(".rio-app-scroll")?.scrollBy({top:plus?104:-104,behavior:reduceMotion?"auto":"smooth"});return true;
 }else return false;
 if(refresh&&owned)Rio.render();return true;
}
document.addEventListener("change",e=>{if(e.target.matches?.("[data-media-seek]")&&Number.isFinite(player.duration)){player.currentTime=Math.max(0,Math.min(player.duration,Number(e.target.value)));syncMusic()}});
document.addEventListener("input",e=>{const t=e.target;if(!t.dataset?.rioSlider)return;const k=t.dataset.rioSlider;if(k==="brightness"){local.brightness=Number(t.value);applyDisplay()}else if(k==="volume"){local.volume=Number(t.value);player.volume=local.volume/100;syncMusic()}else return;t.parentElement.querySelector("b").textContent=t.value+"%";saveSettings()});
window.RioApps={render,action,tick,notify:addNotification,stopSensors:stopSensor};
})();
