/* RiOS simulator conversation engine. Key is closure-only, never persisted. */
(() => {
  'use strict';
  let key = '', real = false, model = 'deepseek-flash', voice = 'stella', readAloud = false;
  let R = null, epoch = 0, request = null, recording = null, player = null, playerURL = null;
  let history = [], proposal = null, message = '', wait = false, chatDraft = '', connected = false;
  let memories=[],memoryOnce=false,memoryStored=false;const MEMORY_KEY='rios.owner-memory.v1';
  let micId='', devices=[], recent=null, previewAudio=null, micStatus='选择麦克风后，点击开始说话。';
  const local = {role:'assistant', content:'你好，我是 RiOS。需要我帮你做什么？'};
  history.push(local);
  const endpoint = path => '/api/' + path;
  const valid = id => id === epoch;
  const stopAudio = () => {
    if (previewAudio) {previewAudio.pause();previewAudio.src='';previewAudio=null;}
    if (player) { player.pause(); player.src = ''; player = null; }
    if (playerURL) { URL.revokeObjectURL(playerURL); playerURL = null; }
    if ('speechSynthesis' in window) window.speechSynthesis.cancel();
  };
  const refresh = () => { if (R) R.render(); };
  const set = (mode, label) => { R.setMode(mode,label); R.setStatus(label); };
  function closeCapture(rec) {
    if (!rec || rec.closed) return;
    rec.closed=true; clearTimeout(rec.timer);
    if (rec.processor) { rec.processor.onaudioprocess=null; if(rec.processor.port){rec.processor.port.onmessage=null;try{rec.processor.port.close()}catch{}} try{rec.processor.disconnect();}catch{} }
    if(rec.gain)try{rec.gain.disconnect()}catch{}
    if (rec.source) try{rec.source.disconnect();}catch{}
    if (rec.stream) rec.stream.getTracks().forEach(t=>t.stop());
    if (rec.ctx) rec.ctx.close().catch(()=>{});
  }
  function halt(announce = true) {
    ++epoch; if(request) request.abort(); request=null;
    if(recording){closeCapture(recording);recording.samples?.fill(0);micStatus="录音已停止，未发送。";} recording=null; stopAudio(); wait=false;if(R)R.state.voiceRecording=false;paintMic();
    if (R) { if(announce) { message='已停止当前对话或录音，不影响其它任务。'; set('idle','已停止'); } refresh(); }
  }
  function clearHistory() {
    halt(false); clearRecent(); history=[local]; proposal=null; message=''; chatDraft='';
    R.state.transcript=''; set('idle','准备就绪'); refresh();
  }
  function resetConnection() {
    connected=false; R.state.live=false;
  }
  const statusErr = err => {
    const c=err?.code || '';
    return ({key_required:'密钥未提交或格式不正确',provider_auth:'DeepSeek 官方拒绝该密钥（401）',provider_forbidden:'DeepSeek 官方拒绝访问（403）',provider_balance:'DeepSeek 余额不足（402）',provider_rate_limit:'DeepSeek 请求频率受限',
      401:'本站登录失效，请重新打开私有站',403:'本站拒绝访问，请重新登录',402:'余额不足',429:'额度或速率限制',503:'服务暂时不可用',
      NETWORK:'网络连接失败',BAD_RESPONSE:'响应格式异常',TIMEOUT:'请求超时',400:'请求格式无效',502:'上游接口返回异常',provider_error:'DeepSeek 接口返回异常',provider_unavailable:'无法连接 DeepSeek 官方服务',provider_format:'DeepSeek 响应格式异常'})[c] || '连接失败，请检查服务配置';
  };
  function encodeWav(wav){
    const b=new Uint8Array(wav);let str='';
    for(let i=0;i<b.length;i+=8192)str+=String.fromCharCode(...b.subarray(i,i+8192));
    return btoa(str);
  }
  async function fetchAPI(name, data, mime, id) {
    if (!real || !key || !valid(id)) throw {code:'key_required'};
    request=new AbortController();
    const ctl=request, timeout=setTimeout(()=>ctl.abort('timeout'),48000);
    try {
      let res;
      try {
        const payload=mime==='audio/wav'?encodeWav(data):JSON.parse(data);
        res=await fetch(endpoint(name),{method:'POST',headers:{'Content-Type':'application/json'},
          body:JSON.stringify({api_key:key,payload}),signal:ctl.signal,credentials:'same-origin',redirect:'error',cache:'no-store',referrerPolicy:'no-referrer'});
      } catch(e) {
        if(!valid(id)) throw {code:'CANCELLED'};
        throw {code:ctl.signal.aborted?'TIMEOUT':'NETWORK'};
      }
      if(!valid(id)) throw {code:'CANCELLED'};
      if(!res.ok){
        let code=res.status;
        try{const j=await res.json();if(j?.ok===false&&['key_required','provider_auth','provider_forbidden','provider_balance','provider_rate_limit','provider_error','provider_unavailable','provider_format'].includes(j.error))code=j.error;}catch{}
        throw {code};
      }
      if(name==='tts') {
        const type=(res.headers.get('Content-Type')||'').split(';')[0].toLowerCase();
        if(!['audio/wav','audio/x-wav','audio/wave','application/octet-stream'].includes(type)) throw {code:'BAD_RESPONSE'};
        const length=Number(res.headers.get('Content-Length'));
        if(length>2500000)throw {code:'BAD_RESPONSE'};
        const bytes=await res.arrayBuffer();
        if(!valid(id)) throw {code:'CANCELLED'};
        if(bytes.byteLength<44||bytes.byteLength>2500000) throw {code:'BAD_RESPONSE'};
        const d=new DataView(bytes);
        if(d.getUint32(0,false)!==0x52494646||d.getUint32(8,false)!==0x57415645) throw {code:'BAD_RESPONSE'};
        return new Blob([bytes],{type:'audio/wav'});
      }
      let json;
      try { json=await res.json(); } catch { throw {code:'BAD_RESPONSE'}; }
      if(!valid(id)) throw {code:'CANCELLED'};
      if(name==='check'){
        if(json.ok!==true||typeof json.available!=='boolean')throw {code:'BAD_RESPONSE'};
        connected=true;R.state.live=true;return json;
      }
      if(json.ok!==true||typeof json.text!=='string'||(name!=='asr'&&!json.text.trim())||json.text.length>20000) throw {code:'BAD_RESPONSE'};
      connected=true; R.state.live=true; return json;
    } finally {clearTimeout(timeout); if(request===ctl)request=null;}
  }
  async function checkConnection(){
    if(!real||!key)return;
    const id=++epoch;wait=true;message='正在验证官方密钥（只查询余额，不生成回复）…';refresh();
    try{
      const a=await fetchAPI('check','{}','application/json',id);
      if(valid(id))message=a.available?'官方密钥验证成功，余额可用。现在可进行对话和语音。':'官方密钥验证成功，但账户余额不足。请在 DeepSeek 检查余额。';
    }catch(e){if(valid(id)){resetConnection();message='验证失败：'+statusErr(e)+'。';}}
    finally{if(valid(id)){wait=false;refresh();}}
  }
  const escaped = x => R.esc(String(x??''));
  function safeProposal(x) {
    if(!x || x.simulated!==true || typeof x.action!=='string' || typeof x.scope!=='string') return null;
    let p;
    try {p=JSON.stringify(x.params??{});}catch{return null;}
    if(p.length>4000 || x.action.length>100 || x.scope.length>200) return null;
    return {action:x.action,scope:x.scope,params:p,simulated:true};
  }
  const sampleReply = text => {
    if(/pcb|电路|原理图|电脑|手机|文件|代码|搜索|任务|CAD|PDF/i.test(text)) {
      return {text:'这是离线模拟：我可以演示任务规划、进度以及文件预览。确认后仅创建演示任务，不会操作任何设备。',proposal:{action:'模拟任务',scope:'RiOS 浏览器演示',params:{request:text.slice(0,280)},simulated:true}};
    }
    return {text:'这是模拟回复。已收到「'+text.slice(0,160)+'」。可在设置中连接你的 DeepSeek 密钥，切换到真实对话。'};
  };
  async function speak(text, id=epoch) {
    if(!text || !valid(id)) return;
    stopAudio();
    if(real){
      wait=true; set('speaking','正在请求语音');refresh();
      try {
        const wav=await fetchAPI('tts',JSON.stringify({text:Array.from(text).slice(0,512).join(''),voice_id:voice,format:'wav'}),'application/json',id);
        if(!valid(id))return;
        playerURL=URL.createObjectURL(wav);player=new Audio(playerURL);
        player.onended=()=>{if(valid(id)){stopAudio();set('idle','准备就绪');refresh();}};
        player.onerror=()=>{if(valid(id)){stopAudio();set('offline','播放失败');refresh();}};
        await player.play();
      }catch(err){if(valid(id)){stopAudio();message='语音：'+statusErr(err)+'。请点击播放重试。';set('offline','语音不可用');refresh();}}
      finally{if(valid(id)){wait=false;refresh();}}
    } else if('speechSynthesis' in window && 'SpeechSynthesisUtterance' in window) {
      const u=new SpeechSynthesisUtterance(text.slice(0,500));u.lang='zh-CN';
      u.onend=()=>{if(valid(id)){set('idle','准备就绪');refresh();}};
      u.onerror=()=>{if(valid(id)){set('idle','本地语音不可用');refresh();}};
      set('speaking','设备本地朗读（模拟）');window.speechSynthesis.speak(u);refresh();
    } else { message='此浏览器不支持本地朗读。';refresh(); }
  }
  function append(role,content) {
    history.push({role,content});if(history.length>21)history=history.slice(-21);
    R.state.transcript=content;
  }
  // Optional owner-curated local memory. Never stores chat or API credentials automatically.
  function loadMemory(){try{const raw=JSON.parse(localStorage.getItem(MEMORY_KEY)||'[]');if(Array.isArray(raw))memories=raw.filter(x=>typeof x==='string'&&x.trim()&&x.length<=300).slice(0,12);memoryStored=memories.length>0}catch{memories=[];memoryStored=false}}
  function saveMemory(){try{if(memories.length)localStorage.setItem(MEMORY_KEY,JSON.stringify(memories));else localStorage.removeItem(MEMORY_KEY);memoryStored=memories.length>0;return true}catch{memoryStored=false;return false}}
  function memoryModal(){const items=memories.map((v,i)=>'<div class="rio-memory-row"><span>'+escaped(v)+'</span><button type="button" data-action="engine.memory-delete" data-value="'+i+'">删除</button></div>').join('');R.modal('本地记忆','<p>你主动添加的短记忆仅保存在当前浏览器本地。不记录密钥、录音、附件或聊天历史。每次真实请求必须单独选择发送记忆。</p>'+items+'<label>添加一条记忆<textarea name="note" class="rio-app-input" maxlength="300" rows="3" placeholder="例如：偏好 ESP32-S3 和简洁 UI"></textarea></label><button type="submit" class="modal-button">保存记忆</button><button type="button" class="modal-button" data-action="engine.memory-once">'+(memoryOnce?'取消下次发送':'下次真实对话使用这些记忆')+'</button><button type="button" class="modal-button" data-action="engine.memory-export">导出 JSON（本机）</button><button type="button" class="modal-button" data-action="engine.memory-clear">清空全部记忆</button><p>'+memories.length+'/12 · '+(memoryStored?'已保存至本地浏览器':'未保存或仅内存')+'</p>',data=>{const n=String(data.note||'').trim();if(!n)return;if(memories.length>=12){R.toast('最多 12 条记忆');return}if(/(?:sk-[A-Za-z0-9_-]{12,}|Bearer\s+[A-Za-z0-9_-]{16,}|api[_ -]?key\s*[:=]|token\s*[:=])/i.test(n)){R.toast('请勿把凭据保存为记忆');return}memories.push(n.slice(0,300));R.toast(saveMemory()?'已保存本地记忆':'浏览器存储不可用，记忆仅在本页有效');memoryModal();});}
  function exportMemory(){const url=URL.createObjectURL(new Blob([JSON.stringify({version:1,memories},null,2)],{type:'application/json'}));const a=document.createElement('a');a.href=url;a.download='RiOS-local-memory.json';a.click();setTimeout(()=>URL.revokeObjectURL(url),1000)}
  async function submit(text, id=++epoch) {
    text=String(text??'').trim().slice(0,2000);
    if(!text || !valid(id))return;
    if(real&&!key){message='先在设置输入密钥并启用真实连接。';refresh();return;}
    chatDraft='';message='';proposal=null;wait=true;
    append('user',text);set('thinking',real?'DeepSeek 正在思考':'模拟思考中');refresh();
    try{
      const useMemory=real&&memoryOnce&&memories.length>0;const requestBody={messages:history.filter(x=>x!==local).slice(-16),model,agent:true,...(useMemory?{memory:memories.slice()}: {})};if(real)memoryOnce=false;
      const ans=real? await fetchAPI('chat',JSON.stringify(requestBody),'application/json',id)
                    : await new Promise(resolve=>setTimeout(()=>resolve(sampleReply(text)),500));
      if(!valid(id))return;
      append('assistant',ans.text);proposal=safeProposal(ans.proposal);
      set(proposal?'approval':'idle',proposal?'等待确认模拟任务':'已完成');
      if(readAloud) await speak(ans.text,id);
    }catch(err){if(valid(id)){resetConnection();message=statusErr(err)+'。未取得真实回答。';set('offline','请求失败');}}
    finally{if(valid(id)){wait=false;refresh();}}
  }
  function wavePCM(samples, sourceRate, count, gain=1) {
    const rate=16000,length=Math.min(15*rate,Math.floor(count*rate/sourceRate));
    const buf=new ArrayBuffer(44+length*2),d=new DataView(buf);
    const ascii=(o,s)=>{for(let i=0;i<s.length;i++)d.setUint8(o+i,s.charCodeAt(i));};
    ascii(0,'RIFF');d.setUint32(4,36+length*2,true);ascii(8,'WAVE');ascii(12,'fmt ');
    d.setUint32(16,16,true);d.setUint16(20,1,true);d.setUint16(22,1,true);d.setUint32(24,rate,true);
    d.setUint32(28,rate*2,true);d.setUint16(32,2,true);d.setUint16(34,16,true);ascii(36,'data');d.setUint32(40,length*2,true);
    for(let i=0;i<length;i++){let a=Math.floor(i*sourceRate/rate),b=Math.min(count,Math.floor((i+1)*sourceRate/rate));let v=0;
      for(let j=a;j<Math.max(a+1,b);j++)v+=samples[j]||0;v=v*gain/Math.max(1,b-a);v=Math.max(-1,Math.min(1,v));d.setInt16(44+2*i,v<0?Math.round(v*32768):Math.round(v*32767),true);}
    return buf;
  }
  function clearRecent(){
    if(previewAudio){previewAudio.pause();previewAudio.src='';previewAudio=null}
    if(recent){URL.revokeObjectURL(recent.url);if(recent.wav)new Uint8Array(recent.wav).fill(0);recent=null}
    paintMic();
  }
  async function readDevices(){
    try{
      devices=(await navigator.mediaDevices.enumerateDevices()).filter(d=>d.kind==='audioinput');
      const list=document.querySelector('#rio-mic-device');
      if(list){const current=micId;list.replaceChildren(new Option('系统默认麦克风',''));devices.forEach((d,i)=>{if(d.deviceId&&d.deviceId!=='default')list.add(new Option(d.label||'麦克风 '+(i+1),d.deviceId))});list.value=current;if(list.value!==current)micId='';}
    }catch{}
  }
  function paintMic(){
    if(!R)return;
    const rec=recording, duration=rec?.rate?rec.count/rec.rate:0;
    const level=rec?.rms||0, db=level>0?Math.max(-90,20*Math.log10(level)):-90;
    const percentage=rec?.ready?Math.max(0,Math.min(100,((db+64)/52)*100)):0;
    const label=rec?(rec.ready?'录音 '+duration.toFixed(1)+' s · '+Math.round(db)+' dBFS':'正在准备麦克风…'):micStatus;
    document.querySelectorAll('[data-mic-meter]').forEach(el=>{el.style.width=percentage+'%'});
    document.querySelectorAll('[data-mic-label]').forEach(el=>el.textContent=label);
    const toggle=document.querySelector('#rio-voice-toggle');if(toggle)toggle.textContent=rec?'结束录音':'开始说话';
    const test=document.querySelector('#rio-mic-test');if(test)test.disabled=!!rec||wait;
    const play=document.querySelector('#rio-mic-preview');if(play)play.disabled=!recent||!!rec;
    const importButton=document.querySelector('#rio-mic-import');if(importButton)importButton.disabled=!!rec||wait;
    const recognize=document.querySelector('#rio-mic-recognize');if(recognize)recognize.disabled=!recent?.wav||!!rec||wait;
    const select=document.querySelector('#rio-mic-device');if(select)select.disabled=!!rec;
  }
  function captureChunk(rec,inData){
    if(rec.closed||!valid(rec.id)||!rec.samples||!inData?.length)return;
    const n=Math.min(inData.length,rec.samples.length-rec.count);let sq=0,peak=0;
    for(let i=0;i<n;i++){const v=Number.isFinite(inData[i])?inData[i]:0;rec.samples[rec.count+i]=v;sq+=v*v;peak=Math.max(peak,Math.abs(v));}
    rec.count+=n;rec.sumSq+=sq;rec.peak=Math.max(rec.peak,peak);rec.rms=Math.sqrt(sq/Math.max(1,n));rec.peakRms=Math.max(rec.peakRms,rec.rms);
    if(rec.count>=rec.samples.length)finishTalk();
  }
  async function startTalk({localOnly=false,hold=false}={}){
    if(recording||wait)return;
    if(!localOnly&&!real){R.go('chat');message='请先配置 DeepSeek 密钥。可以在右侧用“测试麦克风”免费录音试听，不联网。';set('idle','离线模拟');refresh();return;}
    if((!localOnly&&!key)||!navigator.mediaDevices?.getUserMedia){message='语音不可用：请检查麦克风权限和安全页面。';R.go('chat');refresh();return;}
    stopAudio();clearRecent();const id=++epoch,rec={id,localOnly,hold,closed:false,ready:false,stream:null,ctx:null,count:0,samples:null,release:false,sumSq:0,peak:0,peakRms:0,rms:0};
    recording=rec;R.state.voiceRecording=true;micStatus='正在准备麦克风…';R.go('home');set('listening','正在准备麦克风');refresh();paintMic();
    try{
      const C=window.AudioContext||window.webkitAudioContext;if(!C)throw Error('audio');
      const ctx=new C();rec.ctx=ctx;const resumed=ctx.resume().catch(()=>{}); // start within the user gesture
      const audio={channelCount:{ideal:1},echoCancellation:true,noiseSuppression:true,autoGainControl:true};
      if(micId)audio.deviceId={exact:micId};
      const stream=await navigator.mediaDevices.getUserMedia({audio,video:false});rec.stream=stream;
      if(!valid(id)||rec.closed||rec.release){stream.getTracks().forEach(t=>t.stop());return;}
      await resumed;if(ctx.state!=='running')await ctx.resume();
      if(ctx.state!=='running'||!valid(id)||rec.closed||rec.release){closeCapture(rec);if(valid(id))throw Error('context');return;}
      rec.rate=ctx.sampleRate;if(rec.rate<8000||rec.rate>96000)throw Error('rate');
      rec.samples=new Float32Array(Math.ceil(rec.rate*15));rec.source=ctx.createMediaStreamSource(stream);
      const gain=ctx.createGain();gain.gain.value=0;rec.gain=gain;
      try{
        if(!ctx.audioWorklet||typeof AudioWorkletNode==='undefined')throw Error('worklet unavailable');
        await ctx.audioWorklet.addModule('mic-capture.js');if(!valid(id)||rec.closed)return;
        const node=new AudioWorkletNode(ctx,'rio-mic-capture',{numberOfInputs:1,numberOfOutputs:1,outputChannelCount:[1],channelCount:1,channelCountMode:'explicit'});
        rec.processor=node;node.port.onmessage=e=>captureChunk(rec,e.data);
      }catch{
        if(!valid(id)||rec.closed)return;
        rec.processor=ctx.createScriptProcessor(2048,1,1);rec.processor.onaudioprocess=e=>captureChunk(rec,e.inputBuffer.getChannelData(0));
      }
      rec.source.connect(rec.processor);rec.processor.connect(gain);gain.connect(ctx.destination);
      rec.ready=true;rec.timer=setTimeout(()=>finishTalk(),15000);micStatus='已开始录音';
      set('listening',rec.localOnly?'本地麦克风测试':'Listening');refresh();paintMic();readDevices();
    }catch(err){if(valid(id)){closeCapture(rec);recording=null;R.state.voiceRecording=false;micStatus=err?.name==='NotAllowedError'?'麦克风权限被拒绝，请允许后重试。':err?.name==='NotFoundError'?'未找到麦克风，请接入设备。':err?.name==='NotReadableError'?'麦克风被占用，请关闭其它录音应用。':'麦克风无法启动，请切换输入设备。';message=micStatus+' 未发送音频。';R.go('chat');set('offline','录音不可用');refresh();paintMic();}}
  }
  async function finishTalk(){
    const rec=recording;if(!rec)return;recording=null;R.state.voiceRecording=false;rec.release=true;closeCapture(rec);if(!valid(rec.id))return;
    const secs=rec.rate?rec.count/rec.rate:0;const avg=Math.sqrt(rec.sumSq/Math.max(1,rec.count));
    if(!rec.ready||secs<.75){if(rec.samples)rec.samples.fill(0);micStatus='录音太短或尚未准备好，未发送。请点击开始，看到录音计时后说 2–3 秒。';message=micStatus;R.go('chat');set('idle','准备就绪');refresh();paintMic();return;}
    const silent=rec.peak<.008||rec.peakRms<.0018;
    const gain=silent?1:Math.max(1,Math.min(5,.82/Math.max(rec.peak,.01)));
    const wav=wavePCM(rec.samples,rec.rate,rec.count,gain);rec.samples.fill(0);const db=20*Math.log10(Math.max(.00001,avg));
    clearRecent();recent={url:URL.createObjectURL(new Blob([wav],{type:'audio/wav'})),secs,db,wav:silent?null:wav.slice(0)};
    micStatus=secs.toFixed(1)+' s · 平均 '+Math.round(db)+' dBFS'+(silent?' · 输入很弱':' · 已采集');
    R.go('chat');
    if(rec.localOnly||silent){message=silent?'几乎没有采到声音，未向 DeepSeek 发送。请换麦克风，或检查系统输入音量后试听。':'本地录音已完成，点右侧“试听录音”检查音质。未发送到 DeepSeek。';set('idle','准备就绪');refresh();paintMic();return;}
    await recognizeWav(wav,rec.id,secs,db);
  }
  async function recognizeWav(wav,id,secs,db){
    wait=true;R.go('chat');set('thinking','正在识别语音');refresh();paintMic();
    try{
      const ans=await fetchAPI('asr',wav,'audio/wav',id);
      if(valid(id)){if(ans.text.trim()){micStatus='已识别 · '+secs.toFixed(1)+' s';await submit(ans.text,id);}else{message='官方识别返回空文字（'+secs.toFixed(1)+'秒，'+Math.round(db)+' dBFS）。请试听录音，确认有人声后可手动再试。';set('idle','准备就绪');}}
    }catch(err){if(valid(id)){resetConnection();message='语音识别：'+statusErr(err)+'。';set('offline','识别失败');}}
    finally{new Uint8Array(wav).fill(0);if(valid(id)){wait=false;refresh();paintMic();}}
  }
  function recognizeRecent(){
    if(!recent?.wav||recording||wait)return;
    if(!real||!key){R.go('settings');message='先配置 DeepSeek 官方密钥，试听录音仍在当前网页内存。';refresh();return;}
    stopAudio();const id=++epoch;recognizeWav(recent.wav.slice(0),id,recent.secs,recent.db);
  }
  async function importRecording(file){
    if(!file||recording||wait)return;
    if(file.size>8*1024*1024){R.toast('录音文件过大，请选择 8MB 以内录音');return;}
    stopAudio();clearRecent();const id=++epoch;wait=true;micStatus='正在本地解码录音…';paintMic();
    let ctx;
    try{
      const C=window.AudioContext||window.webkitAudioContext;if(!C)throw Error('audio');
      ctx=new C();const data=await ctx.decodeAudioData(await file.arrayBuffer());
      if(!valid(id))return;
      const n=Math.min(data.length,Math.floor(data.sampleRate*15)),secs=n/data.sampleRate;
      if(secs<.75)throw Error('short');
      const samples=new Float32Array(n);let peak=0,sq=0;
      for(let ch=0;ch<data.numberOfChannels;ch++){const a=data.getChannelData(ch);for(let i=0;i<n;i++)samples[i]+=a[i]/data.numberOfChannels;}
      for(let i=0;i<n;i++){peak=Math.max(peak,Math.abs(samples[i]));sq+=samples[i]*samples[i]}
      const db=20*Math.log10(Math.max(.00001,Math.sqrt(sq/n)));const silent=peak<.008;
      const wav=wavePCM(samples,data.sampleRate,n,silent?1:Math.max(1,Math.min(5,.82/Math.max(peak,.01))));samples.fill(0);
      recent={url:URL.createObjectURL(new Blob([wav],{type:'audio/wav'})),secs,db,wav:silent?null:wav};micStatus='导入 '+secs.toFixed(1)+' s · '+Math.round(db)+' dBFS'+(data.duration>15?' · 仅前15秒':'');
      message=silent?'录音内容几乎静音。请试听或换一个文件。':'录音已在本地解码。试听后点击“识别试听录音”才会发送给 DeepSeek。';R.go('chat');refresh();
    }catch(e){if(valid(id)){micStatus='无法解码该录音；请用系统录音机录制 WAV / M4A，至少1秒。';R.toast(micStatus);}}
    finally{if(ctx)ctx.close().catch(()=>{});if(valid(id)){wait=false;paintMic();}}
  }
  function listenRecent(){
    if(!recent||recording)return;stopAudio();if(previewAudio)previewAudio.pause();
    previewAudio=new Audio(recent.url);previewAudio.play().catch(()=>R.toast('录音播放失败'));
  }
  function approve(){
    if(!proposal)return;
    const p=proposal;
    if(!window.RioTasks?.addSimulated){message='模拟任务模块不可用，未执行任何操作。';refresh();return;}
    try{
      const id=window.RioTasks.addSimulated(p,R);
      if(!id)throw Error('queue');
      proposal=null;
      append('assistant','模拟任务已创建并加入队列。未执行真实操作。');
      set('thinking','模拟任务进行中');R.go('tasks');refresh();
    }catch{message='任务队列暂不可用。提案未执行，可稍后重试。';refresh();}
  }
  function settingsHTML(){
    return '<section class="engine-pane" aria-label="连接设置"><header class="engine-title">连接设置</header>'+
      '<div class="engine-card"><strong>'+ (real?'真实 DeepSeek 模式':'离线模拟模式')+'</strong><p class="engine-muted">'+(connected?'已通过官方认证':'尚未验证连接')+'</p>'+
      (message?'<p class="engine-notice" role="status">'+escaped(message)+'</p>':'')+'<form id="rio-connection" autocomplete="off"><label>DeepSeek API 密钥<input type="password" name="key" autocomplete="new-password" spellcheck="false" placeholder="'+(key?'已配置 · 留空保留':'输入你的密钥')+'"></label>'+
      '<label>模型<select name="model"><option value="deepseek-flash" '+(model==='deepseek-flash'?'selected':'')+'>DeepSeek Flash</option><option value="deepseek-v4-pro" '+(model==='deepseek-v4-pro'?'selected':'')+'>DeepSeek V4 Pro</option></select></label>'+
      '<label>声音<select name="voice"><option value="stella" '+(voice==='stella'?'selected':'')+'>Stella</option><option value="tide" '+(voice==='tide'?'selected':'')+'>Tide</option></select></label>'+
      '<label class="engine-check"><input type="checkbox" name="real" '+(real?'checked':'')+'>允许真实 API 请求</label>'+
      '<label class="engine-check"><input type="checkbox" name="readAloud" '+(readAloud?'checked':'')+'>自动朗读回答（真实模式消耗语音额度）</label>'+
      '<button type="submit" class="engine-primary">应用设置并验证</button></form>'+
      '<button data-action="engine.clear-key">清除密钥并离线</button><button data-action="engine.memory">本地记忆 · '+memories.length+'</button><p class="engine-muted">密钥仅存在当前网页内存，通过 HTTPS 发送至本站同源代理，再转发至固定的官方 DeepSeek 接口。刷新或关闭网页即清除。不写入浏览器存储。启用后仍需主动发送消息或录音，可能产生 API 费用。</p></div>'+
      '</section>';
  }
  function chatHTML(){
    return '<section class="engine-pane" aria-label="对话"><header class="engine-title">RIO 对话</header><div class="engine-tag">'+(real?'真实 · '+escaped(model):'离线模拟 · 不联网')+(memoryOnce?' · 下次将使用本地记忆':'')+'</div>'+
      '<div class="engine-log" aria-live="polite">'+history.slice(-8).map(m=>'<div class="engine-bubble '+m.role+'"><span>'+ (m.role==='user'?'你':'RIO')+'</span><p>'+escaped(m.content)+'</p></div>').join('')+'</div>'+
      (proposal?'<div class="engine-card"><strong>模拟任务确认</strong><p>'+escaped(proposal.action)+'</p><small>'+escaped(proposal.scope)+'</small><details><summary>参数</summary><p>'+escaped(proposal.params)+'</p></details><div class="engine-row"><button data-action="engine.approve">确认模拟</button><button data-action="engine.reject">拒绝</button></div><p class="engine-muted">仅浏览器演示，不控制电脑或手机。</p></div>':'')+
      (message?'<p class="engine-notice">'+escaped(message)+'</p>':'')+
      '<form id="rio-chat" autocomplete="off"><label class="engine-input"><input name="message" maxlength="2000" value="'+escaped(chatDraft)+'" placeholder="说点什么…"></label><button type="submit" class="engine-primary" '+(wait?'disabled':'')+'>发送</button></form>'+
      '<div class="engine-row"><button data-action="engine.voice-toggle">说话</button><button data-action="engine.speak">朗读回复</button><button data-action="engine.stop">停止</button><button data-action="engine.clear-chat">清空</button></div></section>';
  }
  function render(page,params,Rio){
    R=Rio;if(page!=='settings'&&page!=='chat')return false;
    let old=document.querySelector?.('#rio-chat [name=message]');if(old)chatDraft=old.value;
    R.view.innerHTML=page==='settings'?settingsHTML():chatHTML();
    const log=R.view.querySelector?.('.engine-log');if(log)log.scrollTop=log.scrollHeight;
    return true;
  }
  function action(name,payload,Rio) {
    R=Rio;
    switch(name){
      case 'engine.settings':R.go('settings');return true;
      case 'engine.chat':case 'send-message':R.go('chat');return true;
      case 'talk-start':case 'engine.ptt.start':startTalk({hold:true});return true;
      case 'engine.voice-toggle':if(recording)finishTalk();else startTalk();return true;
      case 'engine.mic-test':startTalk({localOnly:true});return true;
      case 'engine.mic-preview':listenRecent();return true;
      case 'engine.mic-import':document.querySelector('#rio-mic-file')?.click();return true;
      case 'engine.mic-recognize':recognizeRecent();return true;
      case 'talk-end':case 'engine.ptt.stop':if(recording?.hold)finishTalk();return true;
      case 'stop':case 'engine.stop':halt();return true;
      case 'continue':if(proposal){R.go('chat');message='请确认具体模拟任务。';refresh();}else{R.go('chat');}return true;
      case 'engine.approve':approve();return true;
      case 'engine.reject':proposal=null;message='已拒绝模拟任务。';set('idle','准备就绪');refresh();return true;
      case 'engine.clear-key':halt(false);clearRecent();key='';real=false;resetConnection();message='已清除密钥，恢复离线模拟。';refresh();return true;
      case 'engine.clear-chat':clearHistory();return true;
      case 'engine.memory':memoryModal();return true;
      case 'engine.memory-once':if(!memories.length){R.toast('请先添加记忆');return true}memoryOnce=!memoryOnce;R.toast(memoryOnce?'下次实际模型请求会包含这些记忆':'已取消发送记忆');memoryModal();return true;
      case 'engine.memory-delete':{const i=Number(payload.value);if(Number.isInteger(i)&&i>=0&&i<memories.length){memories.splice(i,1);if(!memories.length)memoryOnce=false;saveMemory();memoryModal();}return true;}
      case 'engine.memory-clear':memories=[];memoryOnce=false;saveMemory();memoryModal();return true;
      case 'engine.memory-export':exportMemory();return true;
      case 'engine.speak':if(!wait){const m=history.slice().reverse().find(x=>x.role==='assistant');if(m)speak(m.content);}return true;
      default:return false;
    }
  }
  function init(Rio){
    R=Rio;resetConnection();
    if(document.getElementById('rio-engine-css'))return;loadMemory();
    const st=document.createElement('style');st.id='rio-engine-css';
    st.textContent='.engine-pane{box-sizing:border-box;width:100%;height:100%;padding:40px 48px 46px;overflow:auto;scrollbar-width:none;display:flex;flex-direction:column;gap:9px;font:inherit;color:inherit}.engine-pane::-webkit-scrollbar{display:none}.engine-title{text-align:center;font-size:20px;font-weight:600}.engine-tag,.engine-muted{font-size:11px;color:#a1a9b7;text-align:center}.engine-card,.engine-bubble{background:#232831;border-radius:18px;padding:12px;font-size:13px;line-height:1.4}.engine-card p,.engine-bubble p{margin:4px 0;white-space:pre-wrap;overflow-wrap:anywhere}.engine-card label{display:block;font-size:12px;margin:7px 0}.engine-pane input:not([type=checkbox]),.engine-pane select{width:100%;box-sizing:border-box;background:#12151b;border:1px solid #444b58;color:#f2f3f7;border-radius:12px;padding:8px;font:inherit}.engine-pane button{border:0;border-radius:999px;padding:7px 12px;background:#303743;color:#e7edf7;font:inherit;cursor:pointer}.engine-pane button:disabled{opacity:.5}.engine-pane .engine-primary{background:#a6c8ff;color:#17263a;font-weight:600}.engine-row,#rio-chat{display:flex;gap:6px;align-items:center;justify-content:center}.engine-input{flex:1;min-width:0}.engine-log{min-height:80px;overflow:auto;display:flex;flex-direction:column;gap:8px;scrollbar-width:none;flex:1}.engine-bubble.user{align-self:flex-end;background:#334563}.engine-bubble.assistant{align-self:flex-start}.engine-bubble span{font-size:10px;color:#a6c8ff}.engine-notice{font-size:11px;color:#e3cbb1;margin:0}.engine-check{display:flex!important;gap:5px;align-items:center}.engine-pane form button[type=submit]{white-space:nowrap}';
    document.head.append(st);
    document.addEventListener('input',e=>{if(e.target.matches('#rio-chat [name=message]'))chatDraft=e.target.value;});
    document.addEventListener('submit',e=>{
      if(e.target.id==='rio-chat'){
        e.preventDefault();if(!wait&&!recording){const s=new FormData(e.target).get('message');e.target.reset();chatDraft='';submit(s);}
      } else if(e.target.id==='rio-connection'){
        e.preventDefault();const f=new FormData(e.target),newKey=String(f.get('key')||'').trim();halt(false);
        if(newKey){if(!/^[!-~]{16,256}$/.test(newKey)){message='密钥格式无效';refresh();return;}key=newKey;}
        model=f.get('model')==='deepseek-v4-pro'?'deepseek-v4-pro':'deepseek-flash';
        voice=f.get('voice')==='tide'?'tide':'stella';readAloud=f.has('readAloud');
        real=f.has('real')&&!!key;resetConnection();message=real?'正在验证密钥…':f.has('real')?'先输入密钥。':'离线模拟已启用。';set('idle','准备就绪');refresh();if(real)checkConnection();
      }
    });
    document.querySelector('#rio-mic-device')?.addEventListener('change',e=>{micId=e.target.value;});
    document.querySelector('#rio-mic-file')?.addEventListener('change',e=>{const f=e.target.files?.[0];e.target.value='';if(f)importRecording(f);});
    window.addEventListener('pagehide',()=>{halt(false);clearRecent();key='';real=false;memoryOnce=false;});
    document.addEventListener('visibilitychange',()=>{if(document.hidden&&recording?.ready){halt(false);micStatus='页面切换，录音已停止（未发送）';paintMic();}});
    readDevices();paintMic();
  }
  window.RioEngine={render,action,init,tick(){paintMic()}};
})();
