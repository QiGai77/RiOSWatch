package org.rios.companion;
import android.app.Notification;
import android.os.Bundle;
import android.os.Process;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

/** System bound only after owner grants Notification Access. No historical enumeration. */
public final class NoticeListener extends NotificationListenerService {
    static volatile NoticeListener current;
    @Override public void onListenerConnected(){current=this;}
    private void endCurrentListener(){
        if(current!=this)return; // a late callback cannot stop a replacement listener
        current=null;
        PhoneSession s=PhoneSyncService.session;if(s!=null&&s.needsListener())s.stop(PhoneStopReason.PERMISSION);
    }
    @Override public void onListenerDisconnected(){endCurrentListener();}
    @Override public void onDestroy(){endCurrentListener();super.onDestroy();}
    @Override public void onNotificationPosted(StatusBarNotification sbn){
        if(sbn!=null&&LocalWatchPolicy.ownsRoute(this,sbn.getPackageName())){
            // Explicit BLE route has priority, including during disconnect/revocation. Never fall back to HTTPS.
            Notification n=sbn.getNotification();
            BleCompanionService local=BleCompanionService.current;
            if(local!=null&&Process.myUserHandle().equals(sbn.getUser())&&n!=null&&n.visibility!=Notification.VISIBILITY_SECRET
                    &&!Notification.CATEGORY_CALL.equals(n.category)&&!Notification.CATEGORY_SYSTEM.equals(n.category))
                local.notice(sbn.getPackageName(),sbn.getKey());
            return;
        }
        PhoneSession s=PhoneSyncService.session;if(s!=null&&allowed(sbn,s))s.postNotice(sbn.getKey(),sbn.getPackageName());
    }
    @Override public void onNotificationRemoved(StatusBarNotification sbn){
        PhoneSession s=PhoneSyncService.session;if(s!=null&&sbn!=null)s.removeNotice(sbn.getKey());
    }
    static boolean allowed(StatusBarNotification n,PhoneSession s){
        // Filter the explicit allowlist and profile before accessing notification fields.
        if(n==null||!s.allowsPackage(n.getPackageName())||!Process.myUserHandle().equals(n.getUser()))return false;
        Notification a=n.getNotification();
        return a!=null&&a.visibility!=Notification.VISIBILITY_SECRET&&!Notification.CATEGORY_CALL.equals(a.category)&&!Notification.CATEGORY_SYSTEM.equals(a.category);
    }
    /** Only query keys observed during this lease; never enumerate old notifications or read their text. */
    java.util.Set<String> activeKeys(java.util.List<PhoneSession.NoticeRef> refs,PhoneSession s){
        try{
            java.util.Map<String,String> known=new java.util.HashMap<>();
            for(PhoneSession.NoticeRef ref:refs)known.put(ref.key,ref.pkg);
            java.util.Set<String> active=new java.util.HashSet<>();
            StatusBarNotification[] rows=getActiveNotifications(known.keySet().toArray(new String[0]));
            if(rows==null)return null;
            for(StatusBarNotification row:rows)if(allowed(row,s)&&row.getPackageName().equals(known.get(row.getKey())))active.add(row.getKey());
            return active;
        }catch(RuntimeException e){return null;}
    }
    /** Read only the explicitly selected still-active notification after the owner opens preview. */
    String[] preview(PhoneSession.NoticeRef ref,PhoneSession s){
        if(!s.allowsPackage(ref.pkg))return null;
        try{
            StatusBarNotification[] arr=getActiveNotifications(new String[]{ref.key});
            if(arr==null||arr.length!=1||!allowed(arr[0],s)||!ref.pkg.equals(arr[0].getPackageName())||!ref.key.equals(arr[0].getKey()))return null;
            Bundle b=arr[0].getNotification().extras;if(b==null)return null;
            CharSequence t=b.getCharSequence(Notification.EXTRA_TITLE),text=b.getCharSequence(Notification.EXTRA_TEXT);
            String title=PhoneSession.clean(t,96),body=PhoneSession.clean(text,256);
            if(title.isEmpty())title="Selected notification";
            if(PhoneSession.sensitive(title+" "+body))return null;
            return new String[]{title,body};
        }catch(RuntimeException e){return null;}
    }
}
