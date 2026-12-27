package org.rios.companion;
import android.Manifest;
import android.app.NotificationManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.pm.PackageManager;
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
import java.util.function.BooleanSupplier;

/** RAM-only opt-in session. All network work bounded; no secrets/content in logs or preferences. */
final class PhoneSession {
    static final class Config {
        final String endpoint,pin,setup,mediaPackage;final Set<String> packages;final boolean details,calls,callControl,renewable;
        Config(String ep,String pin,String setup,Set<String> pkgs,String media,boolean details,boolean calls,boolean ctrl,boolean renewable){
            endpoint=ep;this.pin=pin;this.setup=setup;packages=Set.copyOf(pkgs);mediaPackage=media;this.details=details;this.calls=calls;callControl=ctrl;this.renewable=renewable;
        }
    }
    static final class NoticeRef {final String key,pkg,id;NoticeRef(String k,String p){key=k;pkg=p;id=randomId();}}
    private final PhoneSyncService service;
    private Config initial;
    private final Set<String> packages;
    private final String mediaPackage;
    private final boolean calls,callControl;
    private final MediaLink media;
    private final ScheduledExecutorService io=Executors.newSingleThreadScheduledExecutor();
    private final Handler main=new Handler(Looper.getMainLooper());
    private final AtomicInteger waiting=new AtomicInteger();
    private final Map<String,NoticeRef> notices=new LinkedHashMap<>();
    private volatile boolean active=true,paired=false;
    private volatile PhoneLease lease;
    private volatile JSONArray commands=new JSONArray();
    private volatile String status="正在安全配对";
    private PhoneTransport transport;
    private TelephonyManager telephony;private TelephonyCallback callback;private volatile int teleState=-1;
    private Call currentCall;private String callId,teleId;
    private String lastMedia="",lastCall="";
    PhoneSession(PhoneSyncService s,Config config){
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
    boolean ready(){PhoneLease l=lease;return active&&paired&&l!=null&&l.active(SystemClock.elapsedRealtime());}
    boolean allowsPackage(String p){return ready()&&packages.contains(p);}
    boolean needsListener(){return !packages.isEmpty()||mediaPackage!=null;}
    String status(){return status;}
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
            try{
                Config c=initial;initial=null;if(c==null||!active)return;
                transport=new PhoneTransport(c.endpoint,c.pin,c.setup);
                JSONObject request=json("packages",new JSONArray(packages),"media_package",mediaPackage,"media_details",c.details,"call_state",calls,"call_control",callControl);
                if(c.renewable)request.put("renewable",true);
                long began=SystemClock.elapsedRealtime();
                JSONObject r=transport.pair(request);
                boolean granted=c.renewable&&r.optBoolean("renewable",false);
                lease=new PhoneLease(began,r.getInt("expires_in"),granted,r.optInt("absolute_expires_in",r.getInt("expires_in")));
                if(!lease.active(SystemClock.elapsedRealtime()))throw new SecurityException("Expired pairing");
                if(!active){transport.close();return;}
                paired=true;status=granted?"已连接 · 可见同步/自动续期":"已连接 · 15 分钟内可见同步";
                io.scheduleWithFixedDelay(this::poll,0,2,TimeUnit.SECONDS);
            }catch(Exception e){stop(PhoneStopReason.PAIR_FAILED);}
        });
    }
    private boolean permissionsOk(){
        NotificationManager n=service.getSystemService(NotificationManager.class);
        if(n==null||!n.areNotificationsEnabled())return false;
        if(needsListener()&&!n.isNotificationListenerAccessGranted(new ComponentName(service,NoticeListener.class)))return false;
        return !calls||service.checkSelfPermission(Manifest.permission.READ_PHONE_STATE)==PackageManager.PERMISSION_GRANTED;
    }
    private void poll(){
        if(!ready()){stop(PhoneStopReason.LEASE_EXPIRED);return;}
        if(!permissionsOk()){stop(PhoneStopReason.PERMISSION);return;}
        try{
            PhoneLease l=lease;
            long began=SystemClock.elapsedRealtime();
            if(l!=null&&l.shouldRenew(began)){
                JSONObject renewal=transport.request("/v1/phone/renew",new JSONObject());
                l.renew(began,renewal.getInt("expires_in"),renewal.getInt("absolute_expires_in"));
                if(!ready()){stop(PhoneStopReason.LEASE_EXPIRED);return;}
            }
            if(calls){JSONObject c=callSnapshot();String text=c.toString();if(!text.equals(lastCall)){transport.request("/v1/phone/event",c);lastCall=text;}}
            if(media!=null){JSONObject m=media.snapshot();String text=m.toString();if(!text.equals(lastMedia)){transport.request("/v1/phone/event",m);lastMedia=text;}}
            JSONObject response=transport.request("/v1/phone/commands",null);commands=response.getJSONArray("commands");
        }catch(Exception e){stop(PhoneStopReason.CONNECTION_LOST);}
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
            if(notices.containsKey(key))return; // no duplicate or history replay
            if(notices.size()>=16)notices.remove(notices.keySet().iterator().next());
            ref=new NoticeRef(key,pkg);notices.put(key,ref);
        }
        send(json("kind","notice","package",pkg,"id",ref.id,"mode","metadata"));
    }
    void removeNotice(String key){
        NoticeRef r; synchronized(notices){r=notices.remove(key);}
        if(r!=null&&ready())send(json("kind","notice_remove","package",r.pkg,"id",r.id));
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
        if(!ready())return;
        if(waiting.incrementAndGet()>32){waiting.decrementAndGet();stop(PhoneStopReason.OVERLOAD);return;}
        try{io.execute(()->{try{if(ready()&&permissionsOk())transport.request("/v1/phone/event",event);}
            catch(Exception e){stop(PhoneStopReason.CONNECTION_LOST);}finally{waiting.decrementAndGet();}});}
        catch(RejectedExecutionException e){waiting.decrementAndGet();}
    }
    void confirm(JSONObject proposal,boolean approve,BooleanSupplier visible){
        if(!ready()||!visible.getAsBoolean())return;
        try{io.execute(()->{
            try{
                if(!ready()||!visible.getAsBoolean())return;
                JSONObject reply=transport.request("/v1/phone/claim",json("id",proposal.getString("id"),"digest",proposal.getString("digest"),"decision",approve?"approve":"reject"));
                if(!approve)return;
                JSONObject c=reply.getJSONObject("command");
                if(!"claimed".equals(c.getString("status"))||!proposal.getString("digest").equals(c.getString("digest"))||!proposal.getString("id").equals(c.getString("id"))||!proposal.getString("action").equals(c.getString("action"))||!proposal.getString("target_id").equals(c.getString("target_id"))||!proposal.getString("app").equals(c.getString("app"))||!proposal.optString("value").equals(c.optString("value")))throw new SecurityException("Changed command");
                main.post(()->{
                    String result="stale";
                    // The local human must still be at the UI; never dispatch from
                    // the network poller or when the phone loses visible focus.
                    if(ready()&&permissionsOk()&&visible.getAsBoolean()){
                        String action=c.optString("action");
                        if(action.startsWith("call.")){
                            Call expected;synchronized(this){expected=Objects.equals(callId,c.optString("target_id"))?currentCall:null;}
                            result=expected!=null?WearCallService.execute(service,expected,action):"stale";
                        }else if(action.startsWith("media.")&&media!=null)result=media.execute(c);else result="unsupported";
                    }
                    String observed=result;
                    try{io.execute(()->{try{if(ready())transport.request("/v1/phone/result",json("id",c.optString("id"),"digest",c.optString("digest"),"status",observed));}
                        catch(Exception e){stop(PhoneStopReason.RESULT_UNCONFIRMED);}});}catch(RejectedExecutionException ignored){}
                });
            }catch(Exception e){status="审批过期或连接失败";} // no automatic retry of claim/action
        });}catch(RejectedExecutionException ignored){}
    }
    void stop(){stop(PhoneStopReason.USER);}
    void stop(PhoneStopReason reason){
        synchronized(this){if(!active)return;status=reason.text;active=false;paired=false;initial=null;lease=null;currentCall=null;callId=null;teleId=null;commands=new JSONArray();}
        synchronized(notices){notices.clear();}
        if(media!=null)media.clear();
        if(telephony!=null&&callback!=null)try{telephony.unregisterTelephonyCallback(callback);}catch(RuntimeException ignored){}
        try{io.execute(()->{if(transport!=null)transport.close();});}catch(RejectedExecutionException ignored){}
        io.shutdown();service.finishSession(this,reason);
    }
}
