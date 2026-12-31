package org.rios.companion;

import android.Manifest;
import android.app.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.media.AudioManager;
import android.media.ToneGenerator;
import android.net.Uri;
import android.os.*;
import org.json.*;
import java.util.*;
import java.util.concurrent.*;

/** User-started, visible, local BLE session; no HTTPS/model/boot restart dependency. */
public final class BleCompanionService extends Service {
    static final String CONNECT="org.rios.companion.LOCAL_CONNECT",STOP="org.rios.companion.LOCAL_STOP";
    static volatile BleCompanionService current;
    private static final String CHANNEL="rios_local_watch",TASK_CHANNEL="rios_local_tasks";
    private final Handler main=new Handler(Looper.getMainLooper());
    private final ExecutorService data=Executors.newSingleThreadExecutor();
    private LocalCompanionStore store;private BleCompanionClient client;
    private volatile boolean running=false,flushing=false,closed=false;
    private int startId;
    private final Set<String> terminalErrors=java.util.concurrent.ConcurrentHashMap.newKeySet();
    private String itemKey(LocalCompanionStore.PendingItem p){return p.kind+":"+p.id+":"+p.version;}
    void retryFailed(){terminalErrors.clear();getSharedPreferences("rios_sync_failures",MODE_PRIVATE).edit().clear().apply();drain();}
    private boolean terminal(String e){return Set.of("capacity","stale","conflict","stale_or_unknown","invalid","unsupported","storage").contains(e);}
    private ToneGenerator tone;
    private final LinkedHashMap<String,Long> notices=new LinkedHashMap<>();
    private final Runnable tick=new Runnable(){@Override public void run(){
        if(closed)return;
        if(client!=null&&client.state().ready()){
            if(!flushing)drain();
            client.request("status.get",new JSONObject(),(ok,d,error)->{});
        }
        main.postDelayed(this,30000);
    }};
    @Override public void onCreate(){
        super.onCreate();store=new LocalCompanionStore(this);terminalErrors.addAll(getSharedPreferences("rios_sync_failures",MODE_PRIVATE).getAll().keySet());
        client=new BleCompanionClient(this,this::stateChanged,this::watchEvent);
    }
    private NotificationManager manager(){return getSystemService(NotificationManager.class);}
    private void channels(){
        NotificationManager n=manager();if(n==null)return;
        n.createNotificationChannel(new NotificationChannel(CHANNEL,"RiOS local watch link",NotificationManager.IMPORTANCE_LOW));
        n.createNotificationChannel(new NotificationChannel(TASK_CHANNEL,"RiOS local tasks",NotificationManager.IMPORTANCE_DEFAULT));
    }
    private Notification linkNotification(String detail){
        PendingIntent open=PendingIntent.getActivity(this,430,new Intent(this,MainActivity.class),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop=PendingIntent.getService(this,431,new Intent(this,BleCompanionService.class).setAction(STOP),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(this,CHANNEL).setSmallIcon(android.R.drawable.stat_notify_sync)
            .setContentTitle("RiOS · local watch link").setContentText(detail).setVisibility(Notification.VISIBILITY_PRIVATE)
            .setContentIntent(open).setOngoing(true).addAction(new Notification.Action.Builder(null,"Disconnect",stop).build()).build();
    }
    @Override public int onStartCommand(Intent intent,int flags,int id){
        startId=id;
        if(intent==null||STOP.equals(intent.getAction())){disconnect();return START_NOT_STICKY;}
        if(!CONNECT.equals(intent.getAction())||intent.getStringExtra("address")==null){stopSelf(id);return START_NOT_STICKY;}
        if(checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)!=PackageManager.PERMISSION_GRANTED||
           manager()==null||!manager().areNotificationsEnabled()){
            stopSelf(id);return START_NOT_STICKY;
        }
        channels();
        try{startForeground(42,linkNotification("Connecting your selected watch"));}
        catch(RuntimeException e){stopSelf(id);return START_NOT_STICKY;}
        running=true;current=this;
        client.connect(intent.getStringExtra("address"),intent.getBooleanExtra("new_binding",false));
        main.removeCallbacks(tick);main.postDelayed(tick,10000);
        return START_NOT_STICKY;
    }
    static BleCompanionClient.State snapshot(Context context){
        BleCompanionService s=current;if(s!=null&&!s.closed)return s.client.state();
        BleCompanionClient.Binding b=BleCompanionClient.binding(context);
        return new BleCompanionClient.State("offline",b==null?"":b.id,b==null?"RiOS Watch":b.name,"Not connected",Set.of(),null,BleCompanionClient.lastConfirmedSync(context));
    }
    void request(String op,JSONObject d,BleCompanionClient.Reply r){client.request(op,d,r);}
    void disconnect(){running=false;if(client!=null)client.disconnect();stopTone();stopForeground(STOP_FOREGROUND_REMOVE);stopSelf(startId);}
    private void stateChanged(BleCompanionClient.State state){
        if(closed||!running)return;
        if(manager()!=null&&manager().areNotificationsEnabled())manager().notify(42,linkNotification(state.ready()?"Connected locally · independent of Gateway":state.detail));
        if(state.ready()){
            // A different explicitly paired watch requires current live versions, never history.
            data.execute(()->{
                SharedPreferences p=getSharedPreferences("rios_sync_destination",MODE_PRIVATE);
                String previous=p.getString("id","");if(!state.deviceId.equals(previous)){if(!previous.isEmpty())store.clearWatchSync();p.edit().putString("id",state.deviceId).commit();}
                main.post(this::drain);
            });
        }
    }
    void drain(){
        if(closed||flushing||!client.state().ready())return;flushing=true;
        data.execute(()->{
            List<LocalCompanionStore.PendingItem> pending;try{pending=store.pendingSync(System.currentTimeMillis()/1000);}catch(RuntimeException e){main.post(()->{flushing=false;});return;}
            Set<String> live=new HashSet<>();for(LocalCompanionStore.PendingItem p:pending)live.add(itemKey(p));terminalErrors.retainAll(live);SharedPreferences rejected=getSharedPreferences("rios_sync_failures",MODE_PRIVATE);SharedPreferences.Editor clean=rejected.edit();for(String key:rejected.getAll().keySet())if(!live.contains(key))clean.remove(key);clean.apply();
            main.post(()->{
                if(closed||!client.state().ready()){flushing=false;return;}
                LocalCompanionStore.PendingItem item=null;
                for(LocalCompanionStore.PendingItem x:pending)if(client.state().supports(x.kind)&&!terminalErrors.contains(itemKey(x))){item=x;break;}
                if(item==null){flushing=false;return;}
                final LocalCompanionStore.PendingItem chosen=item;
                client.request(chosen.op,chosen.data,(ok,result,error)->{
                    if(!ok){flushing=false;if("busy".equals(error))main.postDelayed(this::drain,800);
                        else if(terminal(error)){terminalErrors.add(itemKey(chosen));getSharedPreferences("rios_sync_failures",MODE_PRIVATE).edit().putString(itemKey(chosen),error).apply();main.post(this::drain);}return;}
                    if(closed)return;data.execute(()->{try{store.ackSync(chosen);getSharedPreferences("rios_sync_failures",MODE_PRIVATE).edit().remove(itemKey(chosen)).apply();main.post(()->{flushing=false;drain();});}catch(RuntimeException e){main.post(()->{flushing=false;});}});
                });
            });
        });
    }
    private JSONObject watchEvent(String op,JSONObject d){
        if(closed)return PhoneSession.json("ok",false,"error","service_closed");
        try{
            if("experiment.create".equals(op)){
                String id=d.getString("task_id"),title=d.optString("title","Experiment record");
                LocalCompanionStore.checkId(id);if(title.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>64)throw new IllegalArgumentException();
                boolean newTask=store.getTask(id)==null;
                LocalCompanionStore.Task task=store.acceptExperiment(id,title);
                if(newTask)main.post(()->taskNotice(task.id));
                return PhoneSession.json("ok",true,"task_id",task.id,"state",task.state);
            }
            if("phone.find".equals(op)){
                if(!LocalWatchPolicy.allowFindPhone(this))return PhoneSession.json("ok",false,"error","find_not_authorized");
                if(!(d.opt("on") instanceof Boolean))return PhoneSession.json("ok",false,"error","bad_fields");
                boolean on=d.getBoolean("on");if(on&&!startTone())return PhoneSession.json("ok",false,"error","tone_unavailable");if(!on)stopTone();
                return PhoneSession.json("ok",true);
            }
        }catch(Exception e){return PhoneSession.json("ok",false,"error","invalid_or_unavailable");}
        return PhoneSession.json("ok",false,"error","unsupported");
    }
    private void taskNotice(String id){
        NotificationManager n=manager();if(closed||n==null||!n.areNotificationsEnabled())return;
        channels();
        Intent open=new Intent(this,MainActivity.class).setData(Uri.parse("rios://task/"+id)).putExtra("task_id",id);
        PendingIntent into=PendingIntent.getActivity(this,id.hashCode(),open,PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        n.notify("rios-local-task-"+id,7,new Notification.Builder(this,TASK_CHANNEL)
            .setSmallIcon(android.R.drawable.ic_menu_edit).setContentTitle("RiOS · 补充实验记录")
            .setContentText("手表请求了新实验记录，点此打开同一任务。").setVisibility(Notification.VISIBILITY_PRIVATE)
            .setContentIntent(into).setAutoCancel(true).build());
    }
    private synchronized boolean startTone(){
        stopTone();try{tone=new ToneGenerator(AudioManager.STREAM_NOTIFICATION,70);if(!tone.startTone(ToneGenerator.TONE_CDMA_ALERT_CALL_GUARD,8000)){stopTone();return false;}main.postDelayed(this::stopTone,8500);return true;}catch(RuntimeException ignored){stopTone();return false;}
    }
    private synchronized void stopTone(){if(tone!=null){try{tone.stopTone();tone.release();}catch(RuntimeException ignored){}tone=null;}}
    void notice(String pkg,String key){
        if(!LocalWatchPolicy.maySend(this,pkg))return;
        main.post(()->{
            if(closed||!client.state().supports("notice")||!LocalWatchPolicy.maySend(this,pkg))return;
            long now=SystemClock.elapsedRealtime();
            notices.entrySet().removeIf(x->now-x.getValue()>120000);
            if(notices.containsKey(key))return;
            if(notices.size()>=256)notices.remove(notices.keySet().iterator().next());
            notices.put(key,now);
            String source;
            try{source=getPackageManager().getApplicationLabel(getPackageManager().getApplicationInfo(pkg,0)).toString();}
            catch(PackageManager.NameNotFoundException e){source=pkg;}
            source=PhoneSession.clean(source,64);while(source.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>64)source=source.substring(0,source.offsetByCodePoints(source.length(),-1));
            client.request("notice.event",PhoneSession.json("source",source),(ok,d,error)->{});
            // Events lost during disconnect are intentionally not replayed.
        });
    }
    @Override public void onDestroy(){
        closed=true;running=false;stopTone();main.removeCallbacksAndMessages(null);if(current==this)current=null;
        if(client!=null)client.close();data.shutdown();stopForeground(STOP_FOREGROUND_REMOVE);super.onDestroy();
    }
    @Override public IBinder onBind(Intent intent){return null;}
}
