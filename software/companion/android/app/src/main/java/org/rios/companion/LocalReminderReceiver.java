package org.rios.companion;

import android.app.*;
import android.content.*;
import android.net.Uri;
import android.os.Build;

/** Inexact local reminders, resilient to app process death; no exact-alarm permission. */
public final class LocalReminderReceiver extends BroadcastReceiver{
    static final String CHANNEL="rios_phone_reminders";
    static void schedule(Context c,String id,long dueUtc){
        AlarmManager a=c.getSystemService(AlarmManager.class);
        if(a!=null)a.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP,dueUtc*1000,intent(c,id));
    }
    static void cancel(Context c,String id){AlarmManager a=c.getSystemService(AlarmManager.class);if(a!=null)a.cancel(intent(c,id));}
    private static PendingIntent intent(Context c,String id){return PendingIntent.getBroadcast(c,id.hashCode(),new Intent(c,LocalReminderReceiver.class).setData(Uri.parse("rios://reminder/"+id)).putExtra("reminder_id",id),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);}
    @Override public void onReceive(Context c,Intent intent){
        String id=intent.getStringExtra("reminder_id");
        if(id==null||!id.matches("[0-9a-f]{32}"))return;
        try(LocalCompanionStore store=new LocalCompanionStore(c)){
            LocalCompanionStore.Reminder target=store.getReminder(id);
            if(target==null)return;
            if(target.dueUtc>System.currentTimeMillis()/1000){schedule(c,id,target.dueUtc);return;}
            NotificationManager n=c.getSystemService(NotificationManager.class);if(n==null||!n.areNotificationsEnabled())return;
            n.createNotificationChannel(new NotificationChannel(CHANNEL,"RiOS local reminders",NotificationManager.IMPORTANCE_DEFAULT));
            PendingIntent open=PendingIntent.getActivity(c,id.hashCode(),new Intent(c,MainActivity.class),PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
            n.notify(id,8,new Notification.Builder(c,CHANNEL).setSmallIcon(android.R.drawable.ic_popup_reminder).setContentTitle("RiOS 提醒").setContentText(target.title).setVisibility(Notification.VISIBILITY_PRIVATE).setContentIntent(open).setAutoCancel(true).build());
        }catch(RuntimeException ignored){}
    }
}
