package org.rios.companion;
import android.Manifest;
import android.app.*;
import android.companion.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.os.*;
import android.provider.Settings;
import android.text.InputType;
import android.view.*;
import android.widget.*;
import java.util.*;
import java.util.regex.Pattern;
import org.json.*;

public final class MainActivity extends Activity {
    private EditText endpoint,pin,setup,apps,media,watchName;
    private CheckBox mediaDetails,calls,callControl,renewable,remember;
    private Button resumeBinding,removeBinding;private TextView bindingInfo;private static volatile boolean removing=false;
    private TextView state;
    private LinearLayout items;private Button start;
    private final Handler handler=new Handler(Looper.getMainLooper());private volatile boolean resumed=false,focused=false;
    private String rendered="";
    private EditText field(LinearLayout box,String hint,boolean secret){
        EditText e=new EditText(this);e.setSingleLine(true);e.setHint(hint);e.setSaveEnabled(false);
        e.setInputType(InputType.TYPE_CLASS_TEXT|(secret?InputType.TYPE_TEXT_VARIATION_PASSWORD:InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));box.addView(e);return e;
    }
    private TextView text(LinearLayout box,String label,int size){TextView t=new TextView(this);t.setText(label);t.setTextSize(size);t.setPadding(0,8,0,8);box.addView(t);return t;}
    private Button button(LinearLayout box,String label,Runnable r){Button b=new Button(this);b.setText(label);b.setOnClickListener(v->r.run());box.addView(b);return b;}
    private CheckBox check(LinearLayout box,String label){CheckBox c=new CheckBox(this);c.setText(label);c.setSaveEnabled(false);box.addView(c);return c;}
    private String value(EditText e){return e.getText().toString().trim();}
    private void message(String s){new AlertDialog.Builder(this).setMessage(s).setPositiveButton("知道了",null).show();}
    @Override public void onCreate(Bundle b){
        super.onCreate(b);getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        ScrollView scroll=new ScrollView(this);LinearLayout root=new LinearLayout(this);root.setOrientation(LinearLayout.VERTICAL);root.setPadding(28,24,28,24);scroll.addView(root);setContentView(scroll);
        text(root,"RiOS Connect",27);text(root,"仅连接自己的手表与私有网关。默认 15 分钟可见会话，可主动选择较长同步；默认不发送通知标题和正文。",15);
        endpoint=field(root,"https://私有IP:8765",false);pin=field(root,"网关证书 SHA-256（64位）",false);setup=field(root,"本机控制台一次性配对凭证",true);
        apps=field(root,"通知应用包名（逗号分隔，可留空）",false);
        button(root,"选择通知应用（仅本机列表）",()->chooseApps(false));
        media=field(root,"手机音乐应用包名（可留空）",false);button(root,"选择音乐应用",()->chooseApps(true));
        mediaDetails=check(root,"允许显示所选媒体的歌曲名和作者（默认关闭）");
        calls=check(root,"同步真实来电/通话状态（不共享号码或联系人）");
        callControl=check(root,"允许提出接听/挂断请求（需要系统关联、手机逐次确认）");
        renewable=check(root,"允许当前会话自动续期，最多 6 小时（默认关闭；系统可提前结束）");
        remember=check(root,"记住该网关（需主人确认，最长30天，默认关闭）");
        button(root,"打开 Android 通知访问设置",()->startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)));
        button(root,"申请通知/已选择的通话状态权限",this::askPermissions);
        text(root,"系统手表关联（可选，仅实际可见的自有设备）",18);
        watchName=field(root,"实际 BLE 手表广播名称",false);
        button(root,"系统选择器关联实际手表",this::associateWatch);
        button(root,"移除本应用手表关联",this::removeAssociation);
        start=button(root,"开启可见同步会话",this::begin);
        bindingInfo=text(root,"无可信绑定",15);
        resumeBinding=button(root,"一键恢复已记住的同步",this::resumeTrusted);
        removeBinding=button(root,"移除可信绑定",this::removeTrusted);
        button(root,"暂停 / 断开并撤销数据会话",()->{PhoneSession s=PhoneSyncService.session;if(s!=null)s.stop();stopService(new Intent(this,PhoneSyncService.class));});
        state=text(root,"未连接",15);items=new LinearLayout(this);items.setOrientation(LinearLayout.VERTICAL);root.addView(items);
    }
    private void chooseApps(boolean one){
        Intent q=new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
        Map<String,String> appMap=new TreeMap<>();for(ResolveInfo r:getPackageManager().queryIntentActivities(q,0)){
            String p=r.activityInfo.packageName;if(!p.equals(getPackageName()))appMap.put(p,r.loadLabel(getPackageManager()).toString()+" · "+p);
        }
        String[] ids=appMap.keySet().toArray(new String[0]);String[] labels=new String[ids.length];for(int i=0;i<ids.length;i++)labels[i]=appMap.get(ids[i]);
        if(one){new AlertDialog.Builder(this).setTitle("媒体应用").setItems(labels,(d,i)->media.setText(ids[i])).setNegativeButton("取消",null).show();return;}
        boolean[] selected=new boolean[ids.length];Set<String> previous=new HashSet<>(Arrays.asList(value(apps).split(",")));
        for(int i=0;i<ids.length;i++)selected[i]=previous.contains(ids[i]);
        new AlertDialog.Builder(this).setTitle("选择允许通知元数据的应用（最多12个）")
            .setMultiChoiceItems(labels,selected,(d,i,on)->selected[i]=on)
            .setPositiveButton("保存选择",(d,w)->{List<String> list=new ArrayList<>();for(int i=0;i<ids.length;i++)if(selected[i])list.add(ids[i]);
              if(list.size()>12){message("最多选择12个应用");return;}apps.setText(String.join(",",list));}).setNegativeButton("取消",null).show();
    }
    private void askPermissions(){
        List<String> needed=new ArrayList<>();
        if(checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED)needed.add(Manifest.permission.POST_NOTIFICATIONS);
        if(calls.isChecked()&&checkSelfPermission(Manifest.permission.READ_PHONE_STATE)!=PackageManager.PERMISSION_GRANTED)needed.add(Manifest.permission.READ_PHONE_STATE);
        if(!needed.isEmpty())requestPermissions(needed.toArray(new String[0]),21);else message("已授权或不需要额外权限");
    }
    private void associateWatch(){
        String name=value(watchName);if(name.isEmpty()||name.length()>64){message("请输入实际手表 BLE 广播名称；不要猜测设备。");return;}
        CompanionDeviceManager mgr=getSystemService(CompanionDeviceManager.class);if(mgr==null){message("系统关联不可用");return;}
        new AlertDialog.Builder(this).setMessage("将在 Android 系统选择器中查找并确认你输入的实际手表名称："+name+"。只有你在系统界面批准关联才可能获得通话权限。")
            .setNegativeButton("取消",null).setPositiveButton("打开系统选择器",(dialog,n)->{
                try{
                    AssociationRequest req=new AssociationRequest.Builder().addDeviceFilter(new BluetoothLeDeviceFilter.Builder().setNamePattern(Pattern.compile(Pattern.quote(name))).build())
                       .setSingleDevice(true).setDeviceProfile(AssociationRequest.DEVICE_PROFILE_WATCH).setForceConfirmation(true).build();
                    mgr.associate(req,getMainExecutor(),new CompanionDeviceManager.Callback(){
                        @Override public void onAssociationPending(IntentSender sender){try{startIntentSenderForResult(sender,22,null,0,0,0);}catch(IntentSender.SendIntentException e){message("无法打开系统关联设置");}}
                        @Override public void onAssociationCreated(AssociationInfo info){message("关联由系统完成；通话权限仍需系统核实，真实手表待验收。");}
                        @Override public void onFailure(CharSequence error){message("系统未关联设备");}
                    });
                }catch(RuntimeException e){message("系统关联不可用");}
            }).show();
    }
    private void removeAssociation(){
        new AlertDialog.Builder(this).setMessage("移除本 RiOS 应用的手表关联，同时结束当前数据会话？").setNegativeButton("取消",null).setPositiveButton("移除",(d,w)->{
            PhoneSession s=PhoneSyncService.session;if(s!=null)s.stop();
            try{CompanionDeviceManager mgr=getSystemService(CompanionDeviceManager.class);
                for(AssociationInfo a:mgr.getMyAssociations())if(AssociationRequest.DEVICE_PROFILE_WATCH.equals(a.getDeviceProfile()))mgr.disassociate(a.getId());}
            catch(RuntimeException e){message("未能移除关联，可在系统设置撤销");}
        }).show();
    }
    private void begin(){
        if(removing)return;
        if(PhoneSyncService.session!=null&&PhoneSyncService.session.isActive())return;
        try{
            LinkedHashSet<String> list=new LinkedHashSet<>();for(String p:value(apps).split(",")){p=p.trim();if(!p.isEmpty()){
                if(!p.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+")||p.length()>120||p.equals(getPackageName()))throw new Exception();list.add(p);}}
            String player=value(media);if(player.isEmpty())player=null;
            if(list.size()>12||(player!=null&&(!player.matches("[A-Za-z][A-Za-z0-9_]*(\\.[A-Za-z][A-Za-z0-9_]*)+")||player.length()>120)))throw new Exception();
            NotificationManager nm=getSystemService(NotificationManager.class);
            if(!nm.areNotificationsEnabled()){message("必须允许本应用通知，以保持同步状态可见。");return;}
            if((!list.isEmpty()||player!=null)&&!nm.isNotificationListenerAccessGranted(new ComponentName(this,NoticeListener.class))){message("先在系统中手动授予通知访问。");return;}
            if(calls.isChecked()&&checkSelfPermission(Manifest.permission.READ_PHONE_STATE)!=PackageManager.PERMISSION_GRANTED){message("先授予通话状态权限");return;}
            if(callControl.isChecked()&&(!calls.isChecked()||!WearCallService.permitted(this))){message("通话控制需要真实手表系统关联及系统授权；否则仅启用通话状态。");return;}
            if(remember.isChecked()&&!TrustedDevice.rememberedId(this).isEmpty()){message("已有绑定，请先移除后再记住新设备。");return;}
            PhoneSession.Config c=new PhoneSession.Config(value(endpoint),value(pin),value(setup),list,player,mediaDetails.isChecked()&&player!=null,calls.isChecked(),callControl.isChecked(),renewable.isChecked(),remember.isChecked(),null);
            String summary="通知：" + list.size()+" 个已选应用，仅事件元数据；音乐："+(player==null?"关闭":player)+"；通话："+(calls.isChecked()?"状态开启":"关闭")+"。所有操作都需要本机确认。"+(c.remember?" 另向主人申请30天可信绑定。":"")+(c.renewable?" 本次可见会话自动续期，最多 6 小时；可随时停止。":" 本次会话最多 15 分钟。");
            new AlertDialog.Builder(this).setTitle("开启可见同步？").setMessage(summary).setNegativeButton("取消",null).setPositiveButton("开启",(d,w)->{
                PhoneSyncService.pending=c;setup.setText("");startForegroundService(new Intent(this,PhoneSyncService.class));
            }).show();
        }catch(Exception e){message("请检查包名与数量。");}
    }

    private void resumeTrusted(){
        if(removing||(PhoneSyncService.session!=null&&PhoneSyncService.session.isActive()))return;
        TrustedDevice d=TrustedDevice.load(this);if(d==null){message("没有可用绑定，请重新配对。");return;}
        try{
            JSONObject scope=d.scope;NotificationManager n=getSystemService(NotificationManager.class);
            if(n==null||!n.areNotificationsEnabled()){message("必须允许本应用通知。");return;}
            Set<String> list=new LinkedHashSet<>();String player=null;
            if(n.isNotificationListenerAccessGranted(new ComponentName(this,NoticeListener.class))){
                JSONArray a=scope.getJSONArray("packages");for(int i=0;i<a.length();i++)list.add(a.getString(i));
                if(!scope.isNull("media_package"))player=scope.getString("media_package");
            }
            boolean call=scope.getBoolean("call_state")&&checkSelfPermission(Manifest.permission.READ_PHONE_STATE)==PackageManager.PERMISSION_GRANTED;
            boolean control=call&&scope.getBoolean("call_control")&&WearCallService.permitted(this);
            PhoneSession.Config c=new PhoneSession.Config(d.endpoint,d.pin,"",list,player,player!=null&&scope.getBoolean("media_details"),call,control,scope.getBoolean("renewable"),false,d);
            // This explicit button is the opt-in. No service starts automatically.
            PhoneSyncService.pending=c;startForegroundService(new Intent(this,PhoneSyncService.class));
        }catch(Exception e){message("绑定信息不可用，请移除并重新配对。");}
    }
    private void removeTrusted(){
        if(removing)return;
        PhoneSession active=PhoneSyncService.session;if(active!=null&&active.isActive()&&!active.ready())return;
        TrustedDevice d=TrustedDevice.load(this);
        if(d==null){boolean cleared=TrustedDevice.clear(this);message(cleared?"本机记录已清除。如有旧绑定，请在 Gateway 主人侧撤销。":"本机清除失败，请在系统中删除应用数据并撤销 Gateway 绑定。");return;}
        new AlertDialog.Builder(this).setMessage("结束同步、删除本机密钥，并尝试请求 Gateway 撤销？若网络不可用，仍会删除密钥，主人需在网关撤销。")
            .setNegativeButton("取消",null).setPositiveButton("移除",(dialog,w)->{
                removing=true;PhoneSession s=PhoneSyncService.session;if(s!=null)s.stop();
                new Thread(()->{boolean confirmed=d.remove(getApplicationContext());
                    runOnUiThread(()->{removing=false;if(isFinishing()||isDestroyed())return;message(confirmed?"已删除本机绑定，Gateway 已确认撤销。":"Gateway 撤销或本机清除未确认，请在 Gateway 主人侧撤销并检查本机绑定。");});},"rios-remove-binding").start();
            }).show();
    }
    private boolean visible(){return resumed&&focused;}
    private void refresh(){
        if(!resumed)return;PhoneSession s=PhoneSyncService.session;boolean active=s!=null&&s.isActive();
        String remembered=TrustedDevice.rememberedId(this);
        start.setEnabled(!active&&!removing);resumeBinding.setEnabled(!active&&!removing&&!remembered.isEmpty());
        removeBinding.setEnabled(!removing&&(!active||s.ready())&&!remembered.isEmpty());
        remember.setEnabled(remembered.isEmpty()&&!active&&!removing);
        bindingInfo.setText(remembered.isEmpty()?"无可信绑定":"已记住 Gateway（主人确认后可恢复） · "+remembered);
        state.setText(active?s.status():PhoneSyncService.lastStop.display());
        boolean ready=active&&s.ready();
        StringBuilder sig=new StringBuilder(ready?"ready":active?"connecting":"off");
        if(ready)for(PhoneSession.NoticeRef ref:s.notices())sig.append(ref.id);
        if(ready)sig.append(s.commands().toString());
        if(!rendered.equals(sig.toString())){
            rendered=sig.toString();items.removeAllViews();
            if(ready){
                text(items,"已选通知（仅此次会话）",18);
                for(PhoneSession.NoticeRef ref:s.notices()){
                    button(items,ref.pkg+" · 选择单条正文",()->{
                        if(!visible()||PhoneSyncService.session!=s)return;String[] p=s.preview(ref);
                        if(p==null){message("此通知已失效、不可分享或可能含敏感验证码。");return;}
                        new AlertDialog.Builder(this).setTitle("只分享下列通知？").setMessage(p[0]+"\n\n"+p[1])
                            .setNegativeButton("取消",null).setPositiveButton("确认分享",(d,w)->{
                                if(!resumed||PhoneSyncService.session!=s||!s.shareSelected(ref,p[0],p[1]))message("通知已变化，未发送");
                            }).show();
                    });
                }
                text(items,"需本机批准的手表请求",18);JSONArray c=s.commands();
                for(int i=0;i<c.length();i++){JSONObject cmd=c.optJSONObject(i);if(cmd==null)continue;
                    button(items,cmd.optString("action")+" · "+cmd.optString("app"),()->{
                        if(!visible()||PhoneSyncService.session!=s)return;
                        String detail="动作："+cmd.optString("action")+"\n目标："+cmd.optString("app")+"\n目标 ID："+cmd.optString("target_id")+"\n参数："+cmd.optString("value")+"\n摘要："+cmd.optString("digest")+"\n\n仅确认你当前看到且明确要求的操作。不自动执行。";
                        new AlertDialog.Builder(this).setTitle("确认手表请求").setMessage(detail)
                          .setNegativeButton("拒绝",(d,w)->handler.postDelayed(()->s.confirm(cmd,false,this::visible),180))
                          .setPositiveButton("批准一次",(d,w)->{
                              // AlertDialog dismissal restores Activity focus. Run after dismissal,
                              // then re-check visible focus again on actual platform dispatch.
                              handler.postDelayed(()->s.confirm(cmd,true,this::visible),180);
                          }).show();
                    });
                }
            }
        }
        handler.postDelayed(this::refresh,800);
    }
    @Override public void onWindowFocusChanged(boolean focus){super.onWindowFocusChanged(focus);focused=focus;}
    @Override protected void onResume(){super.onResume();resumed=true;handler.removeCallbacksAndMessages(null);handler.post(this::refresh);}
    @Override protected void onPause(){resumed=false;handler.removeCallbacksAndMessages(null);super.onPause();}
}
