package org.rios.companion;

import android.Manifest;
import android.app.*;
import android.companion.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;
import java.util.*;
import java.util.regex.Pattern;
import java.net.URI;
import org.json.*;

/** Native concept navigation and explicit owner actions. PhoneSession owns every remote operation. */
public final class GatewayActivity extends Activity implements ConceptPages.Actions {
    private ConceptPages p;
    private static volatile boolean removing=false;
    private final Handler handler=new Handler(Looper.getMainLooper());
    private volatile boolean resumed=false,focused=false;
    private boolean awaitingPair=false;
    private long startedAt;
    private ConceptPages.Page pairReturn=ConceptPages.Page.SHARE;
    private String rendered="";
    private String value(EditText e){return e.getText().toString().trim();}
    private void message(String s){if(!isFinishing()&&!isDestroyed())new AlertDialog.Builder(this).setMessage(s).setPositiveButton("OK",null).show();}
    @Override public void onCreate(Bundle b){
        super.onCreate(b);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        getWindow().setDecorFitsSystemWindows(false);
        getWindow().setStatusBarColor(android.graphics.Color.TRANSPARENT);
        getWindow().setNavigationBarColor(android.graphics.Color.TRANSPARENT);
        getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        p=new ConceptPages(this,this);setContentView(p.root);
        WindowInsetsController c=getWindow().getInsetsController();
        if(c!=null)c.setSystemBarsAppearance(0,WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS|WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
        p.root.setOnApplyWindowInsetsListener((v,insets)->{
            android.graphics.Insets bars=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());
            android.graphics.Insets ime=insets.getInsets(WindowInsets.Type.ime());
            p.inset.setPadding(bars.left,bars.top,bars.right,Math.max(bars.bottom,ime.bottom));
            return insets;
        });
        p.root.requestApplyInsets();
        PhoneSession s=PhoneSyncService.session;
        if(s!=null&&s.isActive()){
            if(s.ready())p.show(ConceptPages.Page.HOME);
            else {awaitingPair=true;pairReturn=ConceptPages.Page.DISCOVER;startedAt=SystemClock.elapsedRealtime();p.show(ConceptPages.Page.SECURING);}
        }
        getOnBackInvokedDispatcher().registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT,this::goBack);
    }
    private void goBack(){
        switch(p.current){
            case VERIFY:p.show(ConceptPages.Page.DISCOVER);break;
            case SHARE:p.show(ConceptPages.Page.VERIFY);break;
            case SECURING:cancelPair();break;
            case LINKED:case NOTICES:p.show(ConceptPages.Page.HOME);break;
            case PRIVACY:p.show(PhoneSyncService.session!=null&&PhoneSyncService.session.ready()?ConceptPages.Page.HOME:ConceptPages.Page.DISCOVER);break;
            default:finish();
        }
    }
    private boolean validEntry(){
        try{
            URI u=URI.create(value(p.endpoint));String host=u.getHost();
            if(!"https".equals(u.getScheme())||host==null||u.getPort()<1||u.getPort()>65535||u.getUserInfo()!=null||
                u.getRawQuery()!=null||u.getRawFragment()!=null||!(u.getPath().isEmpty()||"/".equals(u.getPath()))||!PhoneTransport.privateAddress(host))
                throw new IllegalArgumentException();
            if(!value(p.pin).matches("(?i)[0-9a-f]{64}")||!value(p.setup).matches("[A-Za-z0-9_-]{32,128}"))throw new IllegalArgumentException();
            return true;
        }catch(RuntimeException e){message("Enter your private HTTPS address, the full 64-character certificate fingerprint, and the complete one-time gateway credential (32–128 characters).");return false;}
    }
    @Override public void navigate(ConceptPages.Page page){
        if(page==ConceptPages.Page.SHARE&&p.current==ConceptPages.Page.VERIFY&&!validEntry())return;
        if(p.current==ConceptPages.Page.SECURING&&awaitingPair&&page!=ConceptPages.Page.SECURING)return;
        View focus=getCurrentFocus();if(focus!=null){getSystemService(InputMethodManager.class).hideSoftInputFromWindow(focus.getWindowToken(),0);focus.clearFocus();}
        p.show(page);
    }
    private String packageName(String pkg){
        try{return getPackageManager().getApplicationLabel(getPackageManager().getApplicationInfo(pkg,0)).toString();}
        catch(PackageManager.NameNotFoundException e){return pkg;}
    }
    @Override public void chooseApps(boolean one){
        Intent q=new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
        Map<String,String> appMap=new TreeMap<>();for(ResolveInfo r:getPackageManager().queryIntentActivities(q,0)){
            String pkg=r.activityInfo.packageName;if(!pkg.equals(getPackageName()))appMap.put(pkg,r.loadLabel(getPackageManager()).toString());
        }
        String[] ids=appMap.keySet().toArray(new String[0]);boolean[] checked=new boolean[ids.length];
        Set<String> previous=new HashSet<>(Arrays.asList(value(p.apps).split(",")));
        for(int i=0;i<ids.length;i++)checked[i]=previous.contains(ids[i]);
        ScrollView scroll=new ScrollView(this);LinearLayout rows=p.ui.column();
        rows.setPadding(p.ui.dp(18),0,p.ui.dp(18),p.ui.dp(8));scroll.addView(rows);
        AlertDialog.Builder b=new AlertDialog.Builder(this).setTitle(one?"Select media player":"Select notification apps").setView(scroll).setNegativeButton("Cancel",null);
        if(!one)b.setPositiveButton("Save",(d,w)->{
            List<String> selected=new ArrayList<>();for(int i=0;i<ids.length;i++)if(checked[i])selected.add(ids[i]);
            if(selected.size()>12){message("Select at most 12 apps.");return;}
            p.apps.setText(String.join(",",selected));p.noticeEnabled.setChecked(!selected.isEmpty());
        });
        AlertDialog dialog=b.create();
        if(!one)p.ui.label(rows,"Up to 12 apps. Notification body is never sent automatically.",12,GlassUi.MUTED,400,5);
        for(int i=0;i<ids.length;i++){
            final int n=i;String id=ids[i];LinearLayout r=p.ui.row();r.setPadding(p.ui.dp(13),p.ui.dp(12),p.ui.dp(10),p.ui.dp(12));r.setBackground(p.ui.glassPill(19));p.ui.add(rows,r,-2,8);
            LinearLayout words=p.ui.column();r.addView(words,new LinearLayout.LayoutParams(0,-2,1));
            p.ui.label(words,appMap.get(id),16,GlassUi.INK,550,0);p.ui.label(words,id,11,GlassUi.MUTED,400,4);
            if(one){r.addView(p.ui.icon("chevron",GlassUi.BLUE),new LinearLayout.LayoutParams(p.ui.dp(20),p.ui.dp(20)));
                r.setOnClickListener(v->{p.media.setText(id);p.mediaEnabled.setChecked(true);dialog.dismiss();});}
            else{CheckBox cb=new CheckBox(this);cb.setContentDescription(appMap.get(id));cb.setButtonTintList(android.content.res.ColorStateList.valueOf(GlassUi.BLUE));cb.setChecked(checked[i]);cb.setSaveEnabled(false);
                cb.setOnCheckedChangeListener((box,on)->checked[n]=on);r.addView(cb,new LinearLayout.LayoutParams(p.ui.dp(42),p.ui.dp(44)));r.setOnClickListener(v->cb.setChecked(!cb.isChecked()));}
            r.setFocusable(true);
        }
        if(ids.length==0)p.ui.label(rows,"No compatible apps found.",14,GlassUi.MUTED,400,8);
        dialog.setOnDismissListener(d->{if(one&&value(p.media).isEmpty())p.mediaEnabled.setChecked(false);if(!one&&value(p.apps).isEmpty())p.noticeEnabled.setChecked(false);});
        dialog.show();
    }
    @Override public void notificationSettings(){startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS));}
    @Override public void askPermissions(){
        List<String> needed=new ArrayList<>();
        if(checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED)needed.add(Manifest.permission.POST_NOTIFICATIONS);
        if(p.calls.isChecked()&&checkSelfPermission(Manifest.permission.READ_PHONE_STATE)!=PackageManager.PERMISSION_GRANTED)needed.add(Manifest.permission.READ_PHONE_STATE);
        if(!needed.isEmpty())requestPermissions(needed.toArray(new String[0]),21);else message("The required permissions are already granted.");
    }
    /** System association belongs to the local GATT workflow, never the HTTPS lease. */
    @Override public void associateWatch(){startActivity(new Intent(this,MainActivity.class).putExtra("show_watch",true));}
    @Override public void removeAssociation(){startActivity(new Intent(this,MainActivity.class).putExtra("show_watch",true));}
    @Override public void pairFromShare(){
        if(removing||awaitingPair||PhoneSyncService.session!=null&&PhoneSyncService.session.isActive())return;
        if(!validEntry())return;
        try{
            LinkedHashSet<String> list=new LinkedHashSet<>();
            if(p.noticeEnabled.isChecked())for(String x:value(p.apps).split(",")){String pkg=x.trim();if(!pkg.isEmpty()){
                if(!pkg.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+")||pkg.length()>120||pkg.equals(getPackageName()))throw new Exception();list.add(pkg);}}
            String player=p.mediaEnabled.isChecked()?value(p.media):null;if(player!=null&&player.isEmpty())player=null;
            if(p.noticeEnabled.isChecked()&&list.isEmpty()){message("Select at least one notification app, or turn notifications off.");return;}
            if(p.mediaEnabled.isChecked()&&player==null){message("Select a media player, or turn media sharing off.");return;}
            if(list.size()>12||(player!=null&&(!player.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+")||player.length()>120)))throw new Exception();
            NotificationManager nm=getSystemService(NotificationManager.class);
            if(nm==null||!nm.areNotificationsEnabled()){message("Enable notifications for RiOS so the foreground session is always visible.");return;}
            if((!list.isEmpty()||player!=null)&&!nm.isNotificationListenerAccessGranted(new ComponentName(this,NoticeListener.class))){message("Grant Android notification access before sharing.");return;}
            if(p.calls.isChecked()&&checkSelfPermission(Manifest.permission.READ_PHONE_STATE)!=PackageManager.PERMISSION_GRANTED){message("Grant phone state permission first.");return;}
            if(p.callControl.isChecked()&&(!p.calls.isChecked()||!WearCallService.permitted(this))){message("Call control needs real Android watch association and system authorization.");return;}
            if(p.remember.isChecked()&&!TrustedDevice.rememberedId(this).isEmpty()){message("Remove your existing trusted binding before remembering a new device.");return;}
            PhoneSession.Config cfg=new PhoneSession.Config(value(p.endpoint),value(p.pin),value(p.setup),list,player,p.mediaDetails.isChecked()&&player!=null,p.calls.isChecked(),p.callControl.isChecked(),p.renewable.isChecked(),p.remember.isChecked(),null);
            String summary="Notifications: "+list.size()+" selected apps, metadata only.\nMedia: "+(player==null?"off":packageName(player))+".\nCalls: "+(cfg.calls?"status on":"off")+".\n\nEvery operation requires phone confirmation. "+(cfg.remember?"Request an owner-confirmed trusted binding for up to 30 days. ":"")+(cfg.renewable?"Visible session may renew for up to 6 hours.":"Visible session lasts at most 15 minutes.");
            new AlertDialog.Builder(this).setTitle("Start visible sync?").setMessage(summary).setNegativeButton("Cancel",null).setPositiveButton("Start",(d,w)->startSession(cfg,ConceptPages.Page.SHARE)).show();
        }catch(Exception e){message("Check the selected app package names and count.");}
    }
    private void startSession(PhoneSession.Config config,ConceptPages.Page from){
        if(awaitingPair||removing||PhoneSyncService.session!=null&&PhoneSyncService.session.isActive())return;
        PhoneSyncService.pending=config;p.setup.setText("");pairReturn=from;startedAt=SystemClock.elapsedRealtime();awaitingPair=true;
        p.secureText.setText("Checking certificate and code");p.show(ConceptPages.Page.SECURING);
        try{startForegroundService(new Intent(this,PhoneSyncService.class));}
        catch(RuntimeException e){PhoneSyncService.pending=null;awaitingPair=false;p.show(from);message("Unable to start a visible sync session.");}
    }
    @Override public void resumeBinding(){
        if(removing||awaitingPair||PhoneSyncService.session!=null&&PhoneSyncService.session.isActive())return;
        TrustedDevice d=TrustedDevice.load(this);if(d==null){message("No available trusted binding. Pair again.");return;}
        try{
            JSONObject scope=d.scope;NotificationManager n=getSystemService(NotificationManager.class);
            if(n==null||!n.areNotificationsEnabled()){message("Enable RiOS notifications before resuming.");return;}
            Set<String> list=new LinkedHashSet<>();String player=null;
            if(n.isNotificationListenerAccessGranted(new ComponentName(this,NoticeListener.class))){
                JSONArray a=scope.getJSONArray("packages");for(int i=0;i<a.length();i++)list.add(a.getString(i));
                if(!scope.isNull("media_package"))player=scope.getString("media_package");
            }
            boolean call=scope.getBoolean("call_state")&&checkSelfPermission(Manifest.permission.READ_PHONE_STATE)==PackageManager.PERMISSION_GRANTED;
            boolean control=call&&scope.getBoolean("call_control")&&WearCallService.permitted(this);
            PhoneSession.Config cfg=new PhoneSession.Config(d.endpoint,d.pin,"",list,player,player!=null&&scope.getBoolean("media_details"),call,control,scope.getBoolean("renewable"),false,d);
            startSession(cfg,ConceptPages.Page.DISCOVER); // explicit user action, never automatic
        }catch(Exception e){message("Binding information is unavailable. Remove it and pair again.");}
    }
    @Override public void cancelPair(){
        if(!awaitingPair)return;awaitingPair=false;PhoneSyncService.pending=null;
        PhoneSession s=PhoneSyncService.session;if(s!=null)s.stop();
        stopService(new Intent(this,PhoneSyncService.class));p.show(pairReturn);
    }
    @Override public void removeBinding(){
        if(removing)return;
        PhoneSession active=PhoneSyncService.session;if(active!=null&&active.isActive()&&!active.ready())return;
        TrustedDevice d=TrustedDevice.load(this);
        if(d==null){boolean cleared=TrustedDevice.clear(this);message(cleared?"Local binding cleared. Revoke any old binding at Gateway.":"Could not clear the local binding. Revoke it at Gateway and check Android app data.");return;}
        new AlertDialog.Builder(this).setTitle("Revoke Gateway authorization?").setMessage("End sync, delete this device key, and request Gateway revocation? If offline, the local key is still deleted but owner revocation may be needed.")
            .setNegativeButton("Cancel",null).setPositiveButton("Revoke",(dialog,w)->{
                removing=true;PhoneSession s=PhoneSyncService.session;if(s!=null)s.stop();
                new Thread(()->{boolean confirmed=d.remove(getApplicationContext());
                    runOnUiThread(()->{removing=false;if(isFinishing()||isDestroyed())return;message(confirmed?"Local binding deleted and Gateway revocation confirmed.":"Revocation or local deletion was not confirmed. Check Gateway and Android binding state.");});},"rios-remove-binding").start();
            }).show();
    }
    @Override public void stopSync(){
        awaitingPair=false;PhoneSyncService.pending=null;PhoneSession s=PhoneSyncService.session;if(s!=null)s.stop();stopService(new Intent(this,PhoneSyncService.class));
    }
    @Override public void renew(){
        PhoneSession s=PhoneSyncService.session;
        if(s==null||!s.requestRenewal())message("Renewal is not authorized, the link is unavailable, or the original cap has been reached.");
        else message("Renewal requested. The timer updates after the authenticated Gateway responds.");
    }
    @Override public void newCode(){
        PhoneSession s=PhoneSyncService.session;
        if(s!=null&&s.isActive()){
            new AlertDialog.Builder(this).setMessage("Stop this session before pairing with a new one-time code? Create that code in your Gateway console.").setNegativeButton("Cancel",null)
                .setPositiveButton("Stop and pair",(d,w)->{stopSync();p.setup.setText("");p.show(ConceptPages.Page.VERIFY);}).show();
        }else{p.setup.setText("");p.show(ConceptPages.Page.VERIFY);message("Request a new setup credential in your Gateway console.");}
    }
    private boolean visible(){return resumed&&focused;}
    private String stopText(PhoneStopReason reason){
        switch(reason){
            case CERTIFICATE_CHANGED:return "Certificate verification failed. Check your Gateway CA and pinned fingerprint.";
            case DEVICE_BUSY:return "Gateway is already using another phone session.";
            case BINDING_UNAVAILABLE:return "Trusted binding is pending, expired, or revoked.";
            case PERMISSION:return "Required Android permissions have been revoked.";
            case CONNECTION_LOST:return "The original session could not be restored.";
            case USER:return "Sync stopped.";
            default:return "Connection not confirmed. Check Gateway, code, certificate and Android permissions.";
        }
    }
    private String commandTitle(String action){
        switch(action){
            case "media.next":return "Skip to the\nnext track?";
            case "media.previous":return "Go to the previous track?";
            case "media.play":return "Play media?";
            case "media.pause":return "Pause media?";
            case "media.stop":return "Stop media?";
            case "media.volume":return "Change media volume?";
            case "call.answer":return "Answer this call?";
            case "call.hangup":return "End this call?";
            default:return "Approve watch request?";
        }
    }
    private void confirmSheet(PhoneSession session,JSONObject cmd){
        if(!visible()||PhoneSyncService.session!=session||!session.ready())return;
        final Dialog dialog=new Dialog(this);
        LinearLayout shell=p.ui.column();shell.setPadding(p.ui.dp(22),p.ui.dp(12),p.ui.dp(22),p.ui.dp(22));
        shell.setBackground(p.ui.solid(0xff232733,30));
        View grip=new View(this);grip.setBackground(p.ui.solid(0xff666d7c,4));p.ui.center(shell,grip,35,3,0);
        p.ui.eyebrow(shell,"YOUR WATCH ASKS",GlassUi.MUTED,16);
        p.ui.label(shell,commandTitle(cmd.optString("action")),28,GlassUi.INK,460,8);
        ScrollView scroll=new ScrollView(this);LinearLayout facts=p.ui.column();scroll.addView(facts);
        LinearLayout.LayoutParams scrollParams=new LinearLayout.LayoutParams(-1,p.ui.dp(170));scrollParams.topMargin=p.ui.dp(13);shell.addView(scroll,scrollParams);
        LinearLayout card=p.ui.card(facts,14,0);
        p.ui.label(card,packageName(cmd.optString("app")),16,GlassUi.INK,550,0);
        p.ui.label(card,"Action: "+cmd.optString("action")+"\nApp: "+cmd.optString("app")+"\nTarget: "+cmd.optString("target_id")+"\nValue: "+cmd.optString("value")+"\nDigest: "+cmd.optString("digest"),11,GlassUi.MUTED,400,8);
        p.ui.label(shell,"Checked against the exact current target. Nothing runs until you approve.",12,GlassUi.MUTED,400,12);
        p.ui.button(shell,"Approve",true,()->{dialog.dismiss();handler.postDelayed(()->{if(PhoneSyncService.session==session)session.confirm(cmd,true,this::visible);},180);},16);
        p.ui.button(shell,"Reject",false,true,()->{dialog.dismiss();handler.postDelayed(()->{if(PhoneSyncService.session==session)session.confirm(cmd,false,this::visible);},180);},8);
        dialog.setContentView(shell);dialog.show();
        Window window=dialog.getWindow();if(window!=null){
            window.addFlags(WindowManager.LayoutParams.FLAG_SECURE|WindowManager.LayoutParams.FLAG_DIM_BEHIND);window.setDimAmount(.65f);
            window.setBackgroundDrawableResource(android.R.color.transparent);window.setLayout(-1,-2);window.setGravity(Gravity.BOTTOM);
        }
    }
    private void refresh(){
        if(!resumed)return;PhoneSession s=PhoneSyncService.session;boolean active=s!=null&&s.isActive(),ready=active&&s.ready();
        if(awaitingPair&&ready){awaitingPair=false;p.show(ConceptPages.Page.LINKED);}
        else if(awaitingPair&&!active&&PhoneSyncService.pending==null&&SystemClock.elapsedRealtime()-startedAt>2200){
            awaitingPair=false;p.show(pairReturn);message(stopText(PhoneSyncService.lastStop));
        }
        if(p.current==ConceptPages.Page.LINKED&&!ready&&!awaitingPair)p.show(active?ConceptPages.Page.HOME:ConceptPages.Page.DISCOVER);
        String remembered=TrustedDevice.rememberedId(this);p.update(s,remembered,removing);
        StringBuilder sig=new StringBuilder(ready?"ready":active?"connecting":"off");
        if(ready){for(PhoneSession.NoticeRef ref:s.notices())sig.append(ref.id);sig.append(s.commands().toString());}
        if(!rendered.equals(sig.toString())){
            rendered=sig.toString();p.items.removeAllViews();
            if(ready){
                LinearLayout card=p.ui.card(p.items,13,6);p.ui.eyebrow(card,"SELECTED NOTICES",GlassUi.MUTED,0);
                if(s.notices().isEmpty())p.ui.label(card,"No selected notifications",14,GlassUi.MUTED,400,12);
                for(PhoneSession.NoticeRef ref:s.notices()){
                    p.ui.rowLink(card,"bell",packageName(ref.pkg),"Preview",()->{
                        if(!visible()||PhoneSyncService.session!=s)return;String[] preview=s.preview(ref);
                        if(preview==null){message("This notification is stale, unavailable, or may contain a sensitive code.");return;}
                        new AlertDialog.Builder(this).setTitle("Share only this notification?").setMessage(preview[0]+"\n\n"+preview[1])
                            .setNegativeButton("Cancel",null).setPositiveButton("Share",(d,w)->{
                                if(!resumed||PhoneSyncService.session!=s||!s.shareSelected(ref,preview[0],preview[1]))message("Notification changed; nothing was sent.");
                            }).show();
                    });p.ui.divider(card);
                }
                LinearLayout requests=p.ui.card(p.items,13,12);p.ui.eyebrow(requests,"WATCH REQUESTS",GlassUi.MUTED,0);
                JSONArray c=s.commands();if(c.length()==0)p.ui.label(requests,"Nothing waiting for approval",14,GlassUi.MUTED,400,12);
                for(int i=0;i<c.length();i++){JSONObject cmd=c.optJSONObject(i);if(cmd==null)continue;p.ui.rowLink(requests,"shield",commandTitle(cmd.optString("action")).replace('\n',' '),"Review",()->confirmSheet(s,cmd));p.ui.divider(requests);}
            }else{
                LinearLayout empty=p.ui.card(p.items,18,6);p.ui.label(empty,"No active notifications",17,GlassUi.INK,500,0);p.ui.label(empty,"Connect to your gateway to start a visible session.",13,GlassUi.MUTED,400,9);
            }
        }
        handler.postDelayed(this::refresh,600);
    }
    @Override public void onWindowFocusChanged(boolean focus){super.onWindowFocusChanged(focus);focused=focus;}
    @Override protected void onResume(){super.onResume();resumed=true;handler.removeCallbacksAndMessages(null);handler.post(this::refresh);}
    @Override protected void onPause(){resumed=false;handler.removeCallbacksAndMessages(null);super.onPause();}
}
