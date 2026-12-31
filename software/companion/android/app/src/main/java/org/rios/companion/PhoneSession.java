package org.rios.companion;
import android.Manifest;
import android.app.NotificationManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.pm.PackageManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.telecom.Call;
import android.telephony.TelephonyCallback;
import android.telephony.TelephonyManager;
import org.json.JSONArray;
import org.json.JSONObject;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.BooleanSupplier;

/** RAM-only opt-in session. All network work bounded; no secrets/content in logs or preferences. */
final class PhoneSession {
    static final class Config {
        final String endpoint,pin,setup,mediaPackage;final Set<String> packages;final boolean details,calls,callControl,renewable,remember;final TrustedDevice trusted;
        Config(String ep,String pin,String setup,Set<String> pkgs,String media,boolean details,boolean calls,boolean ctrl,boolean renewable,boolean remember,TrustedDevice trusted){
            endpoint=ep;this.pin=pin;this.setup=setup;packages=Set.copyOf(pkgs);mediaPackage=media;this.details=details;this.calls=calls;callControl=ctrl;this.renewable=renewable;this.remember=remember;this.trusted=trusted;
        }
    }
    static final class NoticeRef {
        final String key,pkg,id;final long observedAt=SystemClock.elapsedRealtime();
        boolean announced;
        NoticeRef(String k,String p){key=k;pkg=p;id=randomId();}
    }
    static final class Receipt {
        final String id,digest;String observed;boolean needsCheck;
        Receipt(JSONObject p){id=p.optString("id");digest=p.optString("digest");}
    }
    private final PhoneSyncService service;
    private Config initial;
    private final Set<String> packages;
    private final String mediaPackage;
    private final boolean calls,callControl;
    private final MediaLink media;
    private final ScheduledThreadPoolExecutor io=new ScheduledThreadPoolExecutor(1);
    private final Handler main=new Handler(Looper.getMainLooper());
    private final AtomicInteger waiting=new AtomicInteger();
    private final Map<String,NoticeRef> notices=new LinkedHashMap<>();
    private final Map<String,NoticeRef> removals=new LinkedHashMap<>();
    private final ReconnectPolicy reconnect=new ReconnectPolicy();
    private ScheduledFuture<?> nextPoll;
    private ConnectivityManager network;
    private ConnectivityManager.NetworkCallback networkCallback;
    private volatile boolean noticeSyncNeeded=false;
    private volatile boolean reconnectProtocol=false;
    private volatile long connectionGeneration=0;
    // Receipt state is owned by the serial worker. An Android action is never
    // repeated from recovery; only its already-observed status can be reported.
    private Receipt receipt;
    private volatile boolean resultUnconfirmed=false;
    private volatile boolean active=true,paired=false;
    private volatile PhoneLease lease;
    private volatile long lastGatewayRttMs=-1;
    private final AtomicBoolean manualRenewal=new AtomicBoolean();
    private volatile JSONArray commands=new JSONArray();
    private volatile String status="正在安全配对";
    private volatile String bindingStatus="";
    private PhoneTransport transport;
    private TelephonyManager telephony;private TelephonyCallback callback;private volatile int teleState=-1;
    private Call currentCall;private String callId,teleId;
    private String lastMedia="",lastCall="";
    PhoneSession(PhoneSyncService s,Config config){
        io.setRemoveOnCancelPolicy(true);
        io.setExecuteExistingDelayedTasksAfterShutdownPolicy(false);
        io.setContinueExistingPeriodicTasksAfterShutdownPolicy(false);
        service=s;initial=config;packages=config.packages;mediaPackage=config.mediaPackage;calls=config.calls;callControl=config.callControl;
        media=mediaPackage==null?null:new MediaLink(s,mediaPackage,config.details);
    }
    static String randomId(){byte[] b=new byte[12];new SecureRandom().nextBytes(b);return PhoneTransport.hex(b);}
    static JSONObject json(Object... pairs){try{JSONObject o=new JSONObject();for(int i=0;i<pairs.length;i+=2)o.put((String)pairs[i],pairs[i+1]==null?JSONObject.NULL:pairs[i+1]);return o;}catch(Exception e){throw new IllegalArgumentException("JSON fields");}}
    static String clean(CharSequence text,int max){
        if(text==null)return "";StringBuilder s=new StringBuilder();int n=0;
        for(int i=0;i<text.length();){int cp=Character.codePointAt(text,i);i+=Character.charCount(cp);
            if(cp<32||(cp>=0x202a&&cp<=0x202e)||(cp>=0x2066&&cp<=0x2069)||(cp>=0xd800&&cp<=0xdfff))continue;
            String ch=new String(Character.toChars(cp));int bytes=ch.getBytes(StandardCharsets.UTF_8).length;if(n+bytes>max)break;
            n+=bytes;s.append(ch);}
        return s.toString().trim();
    }
    static boolean sensitive(String s){return java.util.regex.Pattern.compile("(?i)(verification code|one.time password|\\botp\\b|验证码|校验码|动态码|安全码)").matcher(s).find();}
    boolean isActive(){return active;}
    private boolean leaseAlive(){PhoneLease l=lease;return active&&paired&&l!=null&&l.active(SystemClock.elapsedRealtime());}
    boolean ready(){return leaseAlive()&&reconnect.online();}
    boolean allowsPackage(String p){return leaseAlive()&&packages.contains(p);}
    boolean needsListener(){return !packages.isEmpty()||mediaPackage!=null;}
    String status(){return status;}
    // Presentation reads only actual, session-scoped values. No model or watch telemetry is invented.
    long remainingMs(){PhoneLease l=lease;return active&&l!=null?l.remaining(SystemClock.elapsedRealtime()):0;}
    long gatewayRttMs(){return ready()?lastGatewayRttMs:-1;}
    boolean resultNeedsReview(){return resultUnconfirmed;}
    int configuredAppCount(){return packages.size();}
    String configuredMediaPackage(){return mediaPackage;}
    boolean isRenewable(){PhoneLease l=lease;return l!=null&&l.isRenewable();}
    boolean canRequestRenewal(){PhoneLease l=lease;return ready()&&l!=null&&l.canRenew(SystemClock.elapsedRealtime())&&!manualRenewal.get();}
    boolean requestRenewal(){
        return canRequestRenewal()&&manualRenewal.compareAndSet(false,true);
    }
    List<NoticeRef> notices(){synchronized(notices){return new ArrayList<>(notices.values());}}
    JSONArray commands(){return commands;}
    void start(){
        if(calls&&service.checkSelfPermission(Manifest.permission.READ_PHONE_STATE)==PackageManager.PERMISSION_GRANTED){
            try{
                telephony=service.getSystemService(TelephonyManager.class);
                class Listener extends TelephonyCallback implements TelephonyCallback.CallStateListener {
                    @Override public void onCallStateChanged(int state){teleState=state;}
                }
                callback=new Listener();telephony.registerTelephonyCallback(service.getMainExecutor(),callback);
            }catch(RuntimeException e){teleState=-1;}
        }
        io.execute(()->{
            boolean restoring=initial!=null&&initial.trusted!=null;
            try{
                Config c=initial;initial=null;if(c==null||!active)return;
                transport=new PhoneTransport(c.endpoint,c.pin,c.trusted==null?c.setup:c.trusted.id);
                JSONObject request=json("packages",new JSONArray(packages),"media_package",mediaPackage,"media_details",c.details,"call_state",calls,"call_control",callControl);
                if(c.renewable)request.put("renewable",true);
                long began=SystemClock.elapsedRealtime();
                JSONObject r=c.trusted==null?transport.pair(request):c.trusted.prove(transport,request,"resume");
                if(c.remember&&c.trusted==null&&active){
                    if(r.optInt("binding_version",0)==1){
                        try{TrustedDevice d=TrustedDevice.enroll(service,transport,c.endpoint,c.pin,r.getString("gateway_id"),request);
                            bindingStatus=" · 已申请可信绑定："+d.id.substring(0,12);
                        }catch(Exception e){bindingStatus=" · 记住设备失败，可继续本次同步";}
                    }else bindingStatus=" · 网关未启用可信绑定";
                }
                boolean granted=c.renewable&&r.optBoolean("renewable",false);
                lease=new PhoneLease(began,r.getInt("expires_in"),granted,r.optInt("absolute_expires_in",r.getInt("expires_in")));
                if(!lease.active(SystemClock.elapsedRealtime()))throw new SecurityException("Expired pairing");
                if(!active){transport.close();return;}
                reconnectProtocol=r.optInt("reconnect_version",0)==1;
                paired=true;connectedStatus();watchNetwork();schedulePoll(0);
            }catch(Exception e){
                TransportFailure failure=TransportFailure.classify(e);
                stop(failure.kind==TransportFailure.Kind.TLS?PhoneStopReason.CERTIFICATE_CHANGED:
                    restoring&&failure.kind==TransportFailure.Kind.FORBIDDEN?PhoneStopReason.BINDING_UNAVAILABLE:
                    restoring&&failure.httpStatus==409?PhoneStopReason.DEVICE_BUSY:
                    failure.kind==TransportFailure.Kind.FORBIDDEN?PhoneStopReason.REVOKED:
                    failure.kind==TransportFailure.Kind.UNAUTHORIZED?PhoneStopReason.REPAIR_REQUIRED:PhoneStopReason.PAIR_FAILED);
            }
        });
    }
    private boolean permissionsOk(){
        NotificationManager n=service.getSystemService(NotificationManager.class);
        if(n==null||!n.areNotificationsEnabled())return false;
        if(needsListener()&&!n.isNotificationListenerAccessGranted(new ComponentName(service,NoticeListener.class)))return false;
        return !calls||service.checkSelfPermission(Manifest.permission.READ_PHONE_STATE)==PackageManager.PERMISSION_GRANTED;
    }
    private void connectedStatus(){
        status=(resultUnconfirmed?"已连接 · 上次操作结果待核对":"已连接 · 可见同步")+bindingStatus;
    }
    private synchronized void schedulePoll(long delay){
        if(!active)return;
        if(nextPoll!=null)nextPoll.cancel(false);
        try{nextPoll=io.schedule(this::poll,delay,TimeUnit.MILLISECONDS);}
        catch(RejectedExecutionException ignored){}
    }
    private synchronized void watchNetwork(){
        if(!active)return;
        try{
            network=service.getSystemService(ConnectivityManager.class);
            if(network==null)return;
            networkCallback=new ConnectivityManager.NetworkCallback(){
                @Override public void onAvailable(Network n){
                    try{io.execute(()->{
                        PhoneLease l=lease;long now=SystemClock.elapsedRealtime();
                        if(active&&l!=null&&reconnect.canProbe(now,l.remaining(now)))schedulePoll(0);
                    });}catch(RejectedExecutionException ignored){}
                }
            };
            network.registerDefaultNetworkCallback(networkCallback);
        }catch(RuntimeException e){networkCallback=null;}
    }
    private void handleFailure(Exception e){
        if(!active)return;
        TransportFailure failure=TransportFailure.classify(e);
        if(!failure.retryable()){
            stop(failure.kind==TransportFailure.Kind.UNAUTHORIZED?PhoneStopReason.REPAIR_REQUIRED:
                failure.kind==TransportFailure.Kind.FORBIDDEN?PhoneStopReason.REVOKED:
                failure.kind==TransportFailure.Kind.TLS?PhoneStopReason.CERTIFICATE_CHANGED:PhoneStopReason.CONNECTION_LOST);
            return;
        }
        PhoneLease l=lease;long now=SystemClock.elapsedRealtime();
        if(l==null||!l.active(now)){stop(PhoneStopReason.LEASE_EXPIRED);return;}
        long delay=reconnect.failed(now,l.remaining(now),failure,ThreadLocalRandom.current().nextInt(251));
        if(delay==ReconnectPolicy.STOP){stop(resultUnconfirmed?PhoneStopReason.RESULT_UNCONFIRMED:PhoneStopReason.CONNECTION_LOST);return;}
        connectionGeneration++;
        commands=new JSONArray();lastMedia="";lastCall="";noticeSyncNeeded=true;
        status="正在重连 · "+((delay+999)/1000)+" 秒后探测";
        schedulePoll(delay);
    }
    private boolean stillLive(){
        if(leaseAlive())return true;
        if(active)stop(PhoneStopReason.LEASE_EXPIRED);
        return false;
    }
    private void poll(){
        if(!stillLive())return;
        if(!permissionsOk()){stop(PhoneStopReason.PERMISSION);return;}
        try{
            boolean recovering=reconnect.recovering();
            if(recovering&&reconnect.expired(SystemClock.elapsedRealtime(),lease.remaining(SystemClock.elapsedRealtime()))){
                stop(resultUnconfirmed?PhoneStopReason.RESULT_UNCONFIRMED:PhoneStopReason.CONNECTION_LOST);return;
            }
            // Probe only the original authenticated lease. A new pairing is
            // never initiated from a timer or Android connectivity callback.
            if(recovering){transport.request("/v1/phone/commands",null);if(!stillLive())return;}
            PhoneLease l=lease;
            long began=SystemClock.elapsedRealtime();
            boolean requested=manualRenewal.getAndSet(false);
            if(l!=null&&(l.shouldRenew(began)||(!recovering&&requested&&l.canRenew(began)))){
                JSONObject renewal=transport.request("/v1/phone/renew",new JSONObject());
                if(!stillLive())return;
                l.renew(began,renewal.getInt("expires_in"),renewal.getInt("absolute_expires_in"));
                if(!stillLive())return;
            }
            if(calls){JSONObject c=callSnapshot();String text=c.toString();if(!text.equals(lastCall)){transport.request("/v1/phone/event",c);if(!stillLive())return;lastCall=text;}}
            if(media!=null){JSONObject m=media.snapshot();String text=m.toString();if(!text.equals(lastMedia)){transport.request("/v1/phone/event",m);if(!stillLive())return;lastMedia=text;}}
            if(noticeSyncNeeded){if(!reconcileNotices()){schedulePoll(1000);return;}if(!stillLive())return;}
            if(receipt!=null&&receipt.needsCheck){reconcileReceipt();if(!stillLive())return;}
            long pollStarted=SystemClock.elapsedRealtime();
            JSONObject response=transport.request("/v1/phone/commands",null);
            long pollRtt=SystemClock.elapsedRealtime()-pollStarted;
            if(!stillLive())return;
            synchronized(this){
                if(!active)return;
                commands=response.getJSONArray("commands");lastGatewayRttMs=pollRtt;reconnect.connected();connectedStatus();schedulePoll(2000);
            }
        }catch(Exception e){handleFailure(e);}
    }
    private boolean reconcileNotices()throws Exception{
        // Clear before fetching so notification callbacks during this fetch
        // can request another pass rather than being silently overwritten.
        noticeSyncNeeded=false;
        List<NoticeRef> refs=notices();
        NoticeListener listener=NoticeListener.current;
        Set<String> known=refs.isEmpty()?Collections.emptySet():listener==null?null:listener.activeKeys(refs,this);
        if(known==null)throw new SecurityException("Notification listener unavailable");
        long now=SystemClock.elapsedRealtime();JSONArray rows=new JSONArray();
        synchronized(notices){
            for(NoticeRef ref:refs)if(notices.get(ref.key)==ref){
                if(!known.contains(ref.key)||now-ref.observedAt>=120_000){
                    notices.remove(ref.key);removals.put(ref.id,ref);
                }else if(reconnectProtocol)rows.put(json("id",ref.id,"package",ref.pkg));
                else if(!ref.announced){notices.remove(ref.key);removals.put(ref.id,ref);}
            }
            // If callbacks changed the map since the snapshot, do not accidentally
            // remove a newer event at the gateway; take another bounded snapshot.
            if(reconnectProtocol&&rows.length()!=notices.size()){noticeSyncNeeded=true;return false;}
        }
        if(!stillLive())return false;
        if(reconnectProtocol){
            transport.request("/v1/phone/event",json("kind","notice_sync","items",rows));
            synchronized(notices){for(NoticeRef ref:refs)if(notices.get(ref.key)==ref)ref.announced=true;removals.clear();}
        }else{
            // Old gateways do not support snapshot repair. Exact ID removal is
            // safe; never resend potentially accepted metadata/body to them.
            List<NoticeRef> old;synchronized(notices){old=new ArrayList<>(removals.values());}
            for(NoticeRef ref:old){if(!stillLive())return false;transport.request("/v1/phone/event",json("kind","notice_remove","id",ref.id,"package",ref.pkg));synchronized(notices){removals.remove(ref.id);}}
        }
        return !noticeSyncNeeded;
    }
    private void reconcileReceipt()throws Exception{
        Receipt r=receipt;if(r==null)return;
        if(!reconnectProtocol){resultUnconfirmed=true;receipt=null;return;}
        JSONObject observed;
        try{observed=transport.commandStatus(r.id,r.digest).getJSONObject("command");}
        catch(TransportFailure e){if(e.httpStatus==409||e.httpStatus==404){resultUnconfirmed=true;receipt=null;return;}throw e;}
        if(!r.id.equals(observed.getString("id"))||!r.digest.equals(observed.getString("digest")))throw new SecurityException("Receipt identity mismatch");
        String remote=observed.getString("status");
        if("claimed".equals(remote)){
            if(r.observed!=null&&stillLive()){
                // Send exactly the previously recorded result, not another claim or action.
                transport.request("/v1/phone/result",json("id",r.id,"digest",r.digest,"status",r.observed));
                receipt=null;resultUnconfirmed=false;
            }else resultUnconfirmed=true; // lost claim: no action was authorized locally
        }else{
            resultUnconfirmed="expired".equals(remote)||"unconfirmed".equals(remote)||(r.observed!=null&&!r.observed.equals(remote));
            receipt=null;
        }
    }
    private synchronized JSONObject callSnapshot(){
        Call c=callControl?WearCallService.exact(service):null;String state=WearCallService.state(c);
        if(c!=null&&!"unavailable".equals(state)){
            if(c!=currentCall){currentCall=c;callId=randomId();}
            return json("kind","call","id",callId,"state",state,"control",true);
        }
        currentCall=null;callId=null;
        String tele=teleState==TelephonyManager.CALL_STATE_RINGING?"ringing":teleState==TelephonyManager.CALL_STATE_OFFHOOK?"active":teleState==TelephonyManager.CALL_STATE_IDLE?"idle":"unavailable";
        if("idle".equals(tele)||"unavailable".equals(tele))teleId=null;else if(teleId==null)teleId=randomId();
        return json("kind","call","id",teleId,"state",tele,"control",false);
    }
    void postNotice(String key,String pkg){
        if(!allowsPackage(pkg)||key==null)return;NoticeRef ref;
        synchronized(notices){
            if(notices.containsKey(key))return;
            if(notices.size()>=16){
                NoticeRef old=notices.remove(notices.keySet().iterator().next());
                removals.put(old.id,old);noticeSyncNeeded=true;
            }
            ref=new NoticeRef(key,pkg);notices.put(key,ref);
        }
        send(json("kind","notice","package",pkg,"id",ref.id,"mode","metadata"));
    }
    void removeNotice(String key){
        NoticeRef r; synchronized(notices){r=notices.remove(key);if(r!=null)removals.put(r.id,r);}
        if(r!=null&&leaseAlive())send(json("kind","notice_remove","package",r.pkg,"id",r.id));
    }
    String[] preview(NoticeRef n){
        NoticeListener l=NoticeListener.current;
        if(!ready()||l==null)return null;
        synchronized(notices){if(notices.get(n.key)!=n)return null;}
        return l.preview(n,this);
    }
    boolean shareSelected(NoticeRef ref,String title,String body){
        // Called by a visible phone dialog after owner sees exact title/body.
        String[] current=preview(ref);
        if(current==null||!title.equals(current[0])||!body.equals(current[1]))return false;
        send(json("kind","notice","package",ref.pkg,"id",ref.id,"mode","selected","title",title,"body",body,"selected",true));return true;
    }
    private void send(JSONObject event){
        if(!leaseAlive())return;
        synchronized(notices){
            if(removals.size()>32){
                if(reconnectProtocol){removals.clear();noticeSyncNeeded=true;}
                else{stop(PhoneStopReason.OVERLOAD);return;}
            }
        }
        if(!ready()){noticeSyncNeeded=true;return;}
        if(waiting.incrementAndGet()>32){
            waiting.decrementAndGet();
            if(reconnectProtocol){noticeSyncNeeded=true;return;}
            stop(PhoneStopReason.OVERLOAD);return;
        }
        try{io.execute(()->{
            try{
                if(!ready()||!permissionsOk()){noticeSyncNeeded=true;return;}
                boolean metadata="notice".equals(event.optString("kind"));
                if(metadata){
                    // A delayed metadata event cannot publish a removed key.
                    synchronized(notices){if(notices.values().stream().noneMatch(n->n.id.equals(event.optString("id"))))return;}
                }
                transport.request("/v1/phone/event",event);
                synchronized(notices){
                    if(metadata){for(NoticeRef r:notices.values())if(r.id.equals(event.optString("id")))r.announced=true;}
                    else removals.remove(event.optString("id"));
                }
            }catch(Exception e){noticeSyncNeeded=true;handleFailure(e);}
            finally{waiting.decrementAndGet();}
        });}catch(RejectedExecutionException e){waiting.decrementAndGet();}
    }
    void confirm(JSONObject proposal,boolean approve,BooleanSupplier visible){
        if(!ready()||!visible.getAsBoolean())return;
        try{io.execute(()->{
            try{
                if(!ready()||!visible.getAsBoolean()||receipt!=null)return;
                receipt=new Receipt(proposal);
                JSONObject reply=transport.request("/v1/phone/claim",json("id",proposal.getString("id"),"digest",proposal.getString("digest"),"decision",approve?"approve":"reject"));
                if(!approve){receipt=null;return;}
                JSONObject c=reply.getJSONObject("command");
                if(!"claimed".equals(c.getString("status"))||!proposal.getString("digest").equals(c.getString("digest"))||!proposal.getString("id").equals(c.getString("id"))||!proposal.getString("action").equals(c.getString("action"))||!proposal.getString("target_id").equals(c.getString("target_id"))||!proposal.getString("app").equals(c.getString("app"))||!proposal.optString("value").equals(c.optString("value")))throw new SecurityException("Changed command");
                final Receipt claimed=receipt;
                final long approvedGeneration=connectionGeneration;
                main.post(()->{
                    String result="stale";
                    // No command execution from recovery or when visible focus/lease is lost.
                    synchronized(this){
                        if(ready()&&connectionGeneration==approvedGeneration&&permissionsOk()&&visible.getAsBoolean()){
                            String action=c.optString("action");
                            if(action.startsWith("call.")){
                                Call expected=Objects.equals(callId,c.optString("target_id"))?currentCall:null;
                                result=expected!=null?WearCallService.execute(service,expected,action):"stale";
                            }else if(action.startsWith("media.")&&media!=null)result=media.execute(c);else result="unsupported";
                        }
                    }
                    String observed=result;
                    try{io.execute(()->{
                        if(!active||receipt!=claimed)return;
                        claimed.observed=observed;
                        if(!ready()){claimed.needsCheck=true;resultUnconfirmed=true;return;}
                        try{transport.request("/v1/phone/result",json("id",claimed.id,"digest",claimed.digest,"status",observed));receipt=null;resultUnconfirmed=false;}
                        catch(Exception e){claimed.needsCheck=true;resultUnconfirmed=true;handleFailure(e);}
                    });}catch(RejectedExecutionException ignored){}
                });
            }catch(Exception e){
                TransportFailure failure=TransportFailure.classify(e);
                if(failure.httpStatus==409){receipt=null;status="审批已过期，请重新查看";}
                else{if(receipt!=null)receipt.needsCheck=true;resultUnconfirmed=true;handleFailure(failure);}
            }
        });}catch(RejectedExecutionException ignored){}
    }
    void stop(){stop(PhoneStopReason.USER);}
    void stop(PhoneStopReason reason){
        synchronized(this){if(!active)return;status=reason.text;active=false;paired=false;initial=null;lease=null;currentCall=null;callId=null;teleId=null;commands=new JSONArray();
            connectionGeneration++;reconnect.stop();if(nextPoll!=null)nextPoll.cancel(false);
            if(network!=null&&networkCallback!=null)try{network.unregisterNetworkCallback(networkCallback);}catch(RuntimeException ignored){}
            networkCallback=null;
        }
        synchronized(notices){notices.clear();removals.clear();}
        if(media!=null)media.clear();
        if(telephony!=null&&callback!=null)try{telephony.unregisterTelephonyCallback(callback);}catch(RuntimeException ignored){}
        try{io.execute(()->{if(transport!=null)transport.close();});}catch(RejectedExecutionException ignored){}
        io.shutdown();service.finishSession(this,reason);
    }
}
