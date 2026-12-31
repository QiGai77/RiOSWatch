package org.rios.companion;
import android.app.*;
import android.content.Intent;
import android.os.IBinder;

/** User-started, visible, finite session. No restart/boot receiver. */
public final class PhoneSyncService extends Service {
    static volatile PhoneSession session;
    static volatile PhoneSession.Config pending;
    static volatile PhoneStopReason lastStop=PhoneStopReason.NONE;
    static final String STOP="org.rios.companion.STOP";
    private int currentStartId;
    private static final String CHANNEL="rios_visible_sync";
    @Override public int onStartCommand(Intent intent,int flags,int startId){
        currentStartId=startId;
        if(intent!=null&&STOP.equals(intent.getAction())){if(session!=null)session.stop();else {lastStop=PhoneStopReason.USER;stopSelf();}return START_NOT_STICKY;}
        if(session!=null&&session.isActive())return START_NOT_STICKY;
        PhoneSession.Config cfg=pending;pending=null;
        if(cfg==null){lastStop=PhoneStopReason.REPAIR_REQUIRED;stopSelf();return START_NOT_STICKY;}
        NotificationManager manager=getSystemService(NotificationManager.class);
        if(manager==null||!manager.areNotificationsEnabled()){lastStop=PhoneStopReason.PERMISSION;stopSelf();return START_NOT_STICKY;}
        manager.createNotificationChannel(new NotificationChannel(CHANNEL,"RiOS 可见同步",NotificationManager.IMPORTANCE_LOW));
        PendingIntent open=PendingIntent.getActivity(this,1,new Intent(this,GatewayActivity.class),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop=PendingIntent.getService(this,2,new Intent(this,PhoneSyncService.class).setAction(STOP),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
        Notification n=new Notification.Builder(this,CHANNEL).setSmallIcon(android.R.drawable.stat_notify_sync)
          .setContentTitle("RiOS 正在同步已选功能").setContentText(cfg.renewable?"自动续期，最多 6 小时；点此查看或停止":"最多 15 分钟；点此查看或停止").setOngoing(true).setVisibility(Notification.VISIBILITY_PUBLIC)
          .setContentIntent(open).addAction(new Notification.Action.Builder(null,"立即停止",stop).build()).build();
        try{startForeground(41,n);}catch(RuntimeException e){lastStop=PhoneStopReason.SERVICE_UNAVAILABLE;stopSelf();return START_NOT_STICKY;}
        synchronized(PhoneSyncService.class){lastStop=PhoneStopReason.NONE;session=new PhoneSession(this,cfg);}
        session.start();return START_NOT_STICKY;
    }
    void finishSession(PhoneSession ended,PhoneStopReason reason){
        // An older worker may finish after the owner has paired again. It cannot stop
        // or overwrite the status of a replacement session.
        synchronized(PhoneSyncService.class){if(session!=ended)return;lastStop=reason;}
        getMainExecutor().execute(()->{synchronized(PhoneSyncService.class){if(session==ended&&!ended.isActive())stopSelf(currentStartId);}});
    }
    @Override public void onTimeout(int startId,int fgsType){PhoneSession s=session;if(s!=null)s.stop(PhoneStopReason.SYSTEM_TIMEOUT);stopSelf(startId);}
    @Override public void onDestroy(){
        PhoneSession s=session;if(s!=null&&s.isActive())s.stop(PhoneStopReason.SYSTEM_STOP);
        synchronized(PhoneSyncService.class){if(session==s)session=null;}
        stopForeground(STOP_FOREGROUND_REMOVE);super.onDestroy();
    }
    @Override public IBinder onBind(Intent intent){return null;}
}
