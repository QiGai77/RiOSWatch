package org.rios.companion;

import android.Manifest;
import android.app.*;
import android.bluetooth.*;
import android.bluetooth.le.ScanFilter;
import android.companion.*;
import android.content.*;
import android.content.pm.*;
import android.os.*;
import android.provider.Settings;
import android.view.*;
import android.widget.*;
import org.json.*;
import java.util.*;

/** User-driven Android device association, BLE controls and versioned offline cards. */
final class WatchPages {
    final MainActivity a;final GlassUi ui;final LocalCompanionStore db;
    private static final int ASSOCIATE=51,PERMISSIONS=52;
    private TextView status,battery;private LinearLayout controls;private String last="";
    private final Map<String,TextView> cardStates=new HashMap<>(),reminderStates=new HashMap<>();
    private boolean reconnect;
    WatchPages(MainActivity a){this.a=a;ui=a.ui;db=a.store;}
    String tr(String c,String e){return a.tr(c,e);}
    void page(){
        cardStates.clear();reminderStates.clear();
        a.header(tr("手表","Watch"),tr("本地连接 · RiOS Connect","Local connection · RiOS Connect"),false);
        BleCompanionClient.State s=BleCompanionService.snapshot(a);
        LinearLayout c=ui.card(a.body,16,16);ui.center(c,ui.localWatchArt(),220,220,0);
        ui.centered(c,s.name,24,GlassUi.INK,500,0);status=ui.centered(c,"",14,GlassUi.MUTED,450,8);battery=ui.centered(c,"",13,GlassUi.MUTED,400,7);
        controls=ui.column();ui.add(c,controls,-2,10);last="";refreshStatus();
        LinearLayout pinned=ui.card(a.body,16,14);ui.eyebrow(pinned,tr("腕上卡片","PINNED CARDS"),GlassUi.BLUE,0);
        for(LocalCompanionStore.Card card:db.listCards())cardStates.put(card.id,ui.rowLink(pinned,"watch",card.title,syncLabel("card",card.id,card.version,card.synced),()->card(card,null)));
        if(db.listCards().isEmpty())ui.label(pinned,tr("还没有卡片。离线可编辑，连接后同步。","No cards yet. Edit offline and sync when connected."),14,GlassUi.MUTED,400,10);
        ui.button(pinned,tr("新建卡片","New card"),false,()->card(null,null),12);
        LinearLayout reminders=ui.card(a.body,16,14);ui.eyebrow(reminders,tr("提醒","REMINDERS"),GlassUi.BLUE,0);
        for(LocalCompanionStore.Reminder r:db.listReminders())reminderStates.put(r.id,ui.rowLink(reminders,"bell",r.title,r.shared?syncLabel("reminder",r.id,r.version,r.synced):tr("仅手机","Phone only"),()->reminder(r)));
        ui.button(reminders,tr("新建提醒","New reminder"),false,()->reminder(null),12);
        LinearLayout preferences=ui.card(a.body,16,14);ui.rowLink(preferences,"bell",tr("应用通知白名单","Notification allowlist"),LocalWatchPolicy.enabled(a)?tr("开启","On"):tr("关闭","Off"),this::allowlist);ui.divider(preferences);
        if(s.supports("phone_find")){Switch find=ui.toggle();find.setChecked(LocalWatchPolicy.allowFindPhone(a));find.setOnCheckedChangeListener((b,x)->LocalWatchPolicy.setFindPhone(a,x));ui.toggleRow(preferences,"watch",tr("允许手表查找手机","Allow watch to find phone"),tr("默认关闭，仅本地连接","Off by default, local link only"),find,null);}
        if(!a.getSharedPreferences("rios_sync_failures",0).getAll().isEmpty())ui.button(preferences,tr("查看并重试未确认同步","Retry rejected sync"),false,()->{BleCompanionService link=BleCompanionService.current;if(link==null)a.note(tr("请先连接手表","Connect watch first"));else{link.retryFailed();a.note(tr("仅重试当前版本","Retrying current versions"));}},8);
        ui.button(a.body,tr("网关与现有连接","Gateway and existing link"),false,()->a.startActivity(new Intent(a,GatewayActivity.class)),16);
    }
    private String syncLabel(String kind,String id,int ver,boolean synced){if(synced)return tr("已同步","Synced");String e=a.getSharedPreferences("rios_sync_failures",0).getString(kind+":"+id+":"+ver,"");return e.isEmpty()?tr("待同步","Pending"):tr("失败：","Rejected: ")+e;}
    void refreshStatus(){
        if(status==null||controls==null)return;BleCompanionClient.State s=BleCompanionService.snapshot(a);
        for(LocalCompanionStore.Card card:db.listCards()){TextView v=cardStates.get(card.id);if(v!=null)v.setText(syncLabel("card",card.id,card.version,card.synced));}
        for(LocalCompanionStore.Reminder r:db.listReminders()){TextView v=reminderStates.get(r.id);if(v!=null)v.setText(r.shared?syncLabel("reminder",r.id,r.version,r.synced):tr("仅手机","Phone only"));}
        status.setText(s.ready()?"●  "+tr("本地已连接","Connected locally"):("offline".equals(s.phase)&&"Not connected".equals(s.detail)?tr("未连接","Not connected"):s.detail));status.setTextColor(s.ready()?GlassUi.MINT:GlassUi.MUTED);
        battery.setText(s.battery!=null?tr("电量 ","Battery ")+s.battery+"%":s.lastSyncUtc>0?tr("上次同步 ","Last sync ")+new java.text.SimpleDateFormat("MM-dd HH:mm",Locale.getDefault()).format(new Date(s.lastSyncUtc*1000)):tr("尚未收到设备状态","No device state received"));
        String signature=s.phase+s.deviceId+s.capabilities+String.valueOf(BleCompanionClient.binding(a)!=null);
        if(signature.equals(last))return;last=signature;controls.removeAllViews();
        if(s.ready()){
            if(s.supports("clock"))ui.button(controls,tr("同步时间","Set clock"),false,()->req("clock.set",PhoneSession.json("utc",System.currentTimeMillis()/1000,"offset_min",TimeZone.getDefault().getOffset(System.currentTimeMillis())/60000)),9);
            if(s.supports("find")){LinearLayout row=ui.row();ui.add(controls,row,-2,9);a.small(row,tr("找手表","Find watch"),()->req("find.set",PhoneSession.json("on",true)));a.small(row,tr("停止响铃","Stop ring"),()->req("find.set",PhoneSession.json("on",false)));}
            if(s.supports("notice"))ui.button(controls,tr("发送测试通知","Send test notice"),false,()->req("notice.test",new JSONObject()),6);
            ui.button(controls,tr("手动断开","Disconnect"),false,()->{BleCompanionService service=BleCompanionService.current;if(service!=null)service.disconnect();},8);
        }else if(BleCompanionService.current!=null){ui.button(controls,tr("停止连接","Stop connecting"),false,()->{BleCompanionService service=BleCompanionService.current;if(service!=null)service.disconnect();},8);}
        else if(BleCompanionClient.binding(a)!=null)ui.button(controls,tr("重新连接","Reconnect"),true,()->begin(true),9);
        else{ui.button(controls,tr("搜索附近手表","Find nearby watch"),true,()->begin(false),9);ui.label(controls,tr("在手表上打开本地配对，核对系统配对码。","Open local pairing on watch and compare the system code."),12,GlassUi.MUTED,400,9);}
        if(BleCompanionClient.binding(a)!=null)ui.button(controls,tr("解绑手表","Unpair watch"),false,true,this::unpair,8);
    }
    private void req(String op,JSONObject data){BleCompanionService service=BleCompanionService.current;if(service==null){a.note(tr("尚未连接","Not connected"));return;}service.request(op,data,(ok,result,error)->a.note(ok?tr("手表已确认","Watch acknowledged"):tr("未确认：","Unconfirmed: ")+error));}
    private void begin(boolean existing){
        reconnect=existing;ArrayList<String> missing=new ArrayList<>();
        for(String perm:new String[]{Manifest.permission.BLUETOOTH_SCAN,Manifest.permission.BLUETOOTH_CONNECT,Manifest.permission.POST_NOTIFICATIONS})if(a.checkSelfPermission(perm)!=PackageManager.PERMISSION_GRANTED)missing.add(perm);
        if(!missing.isEmpty()){a.requestPermissions(missing.toArray(new String[0]),PERMISSIONS);return;}associateOrReconnect();
    }
    void permissionResult(int request){if(request!=PERMISSIONS)return;
        if(a.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)!=PackageManager.PERMISSION_GRANTED||a.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN)!=PackageManager.PERMISSION_GRANTED||a.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED){a.note(tr("权限未授予，可以继续手机离线功能。","Permission not granted. Phone-only features remain available."));return;}associateOrReconnect();
    }
    private void associateOrReconnect(){
        try{
            BluetoothManager m=a.getSystemService(BluetoothManager.class);if(m==null||m.getAdapter()==null||!m.getAdapter().isEnabled()){a.note(tr("请先在系统开启蓝牙，然后重试。","Turn Bluetooth on in Android settings, then retry."));return;}
            if(reconnect){BleCompanionClient.Binding b=BleCompanionClient.binding(a);if(b!=null)connect(b.address,false);return;}
            CompanionDeviceManager c=a.getSystemService(CompanionDeviceManager.class);if(c==null){a.note(tr("系统不支持设备关联","Android device association unavailable"));return;}
            AssociationRequest request=new AssociationRequest.Builder().addDeviceFilter(new BluetoothLeDeviceFilter.Builder().setScanFilter(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(BleCompanionClient.SERVICE)).build()).build()).setSingleDevice(false).setDeviceProfile(AssociationRequest.DEVICE_PROFILE_WATCH).setForceConfirmation(true).build();
            c.associate(request,a.getMainExecutor(),new CompanionDeviceManager.Callback(){
                @Override public void onAssociationPending(IntentSender sender){try{a.startIntentSenderForResult(sender,ASSOCIATE,null,0,0,0);}catch(IntentSender.SendIntentException e){a.error(e);}}
                @Override public void onAssociationCreated(AssociationInfo info){if(info.getDeviceMacAddress()!=null)connect(info.getDeviceMacAddress().toString(),true);else a.note(tr("未获取设备地址","No device address returned"));}
                @Override public void onFailure(CharSequence error){a.note(tr("关联未完成：","Association not completed: ")+error);}
            });
        }catch(Exception e){a.error(e);}
    }
    boolean activityResult(int code,int result,Intent data){if(code!=ASSOCIATE)return false;if(result!=Activity.RESULT_OK)a.note(tr("已取消系统配对","Pairing cancelled"));return true;}
    private void connect(String address,boolean fresh){try{a.startForegroundService(new Intent(a,BleCompanionService.class).setAction(BleCompanionService.CONNECT).putExtra("address",address).putExtra("new_binding",fresh));}catch(Exception e){a.error(e);}}
    private void unpair(){
        new AlertDialog.Builder(a).setTitle(tr("解绑本地手表？","Unpair local watch?")).setMessage(tr("停止本地同步并清除给该手表的待同步数据；手机文件保留。还需在系统蓝牙与手表端取消绑定。","Stops local sync and clears queued data for this watch. Phone files remain. Remove the bond in Android Bluetooth settings and on the watch."))
        .setPositiveButton(tr("解绑","Unpair"),(d,w)->{
            BleCompanionClient.Binding b=BleCompanionClient.binding(a);BleCompanionService s=BleCompanionService.current;if(s!=null)s.disconnect();
            db.clearWatchSync();a.getSharedPreferences("rios_sync_failures",0).edit().clear().commit();LocalWatchPolicy.configure(a,false,Set.of());LocalWatchPolicy.setFindPhone(a,false);BleCompanionClient.clearLocalBinding(a);a.getSharedPreferences("rios_sync_destination",0).edit().clear().commit();
            try{CompanionDeviceManager mgr=a.getSystemService(CompanionDeviceManager.class);if(mgr!=null&&b!=null)for(AssociationInfo i:mgr.getMyAssociations())if(i.getDeviceMacAddress()!=null&&b.address.equalsIgnoreCase(i.getDeviceMacAddress().toString()))mgr.disassociate(i.getId());}catch(Exception e){a.error(e);}
            a.show();a.note(tr("请在系统蓝牙设置及手表端删除绑定","Remove bond in system Bluetooth settings and on watch"));
        }).setNegativeButton(tr("取消","Cancel"),null).show();
    }
    void cardFromTask(LocalCompanionStore.Task t){
        List<String> points=new ArrayList<>();
        if(!t.range.isBlank())points.add(tr("量程：","Range: ")+t.range);
        if(!t.reading.isBlank())points.add(tr("读数：","Reading: ")+t.reading+" "+t.unit);
        if(!t.notes.isBlank())points.add(t.notes);
        if(points.isEmpty()&&!t.instruction.isBlank())points.add(t.instruction);
        String source=null;int version=0;for(LocalCompanionStore.FileEntry f:db.taskFiles(t.id))if(f.sourceTaskId.equals(t.id)&&f.version>version){version=f.version;source=f.id;}
        editCard(null,source,t.title,points);
    }
    void card(LocalCompanionStore.Card existing,String source){
        String title="";List<String> initial=new ArrayList<>();if(source!=null){LocalCompanionStore.FileEntry f=db.getFile(source);if(f!=null){title=f.name;if(f.mime.startsWith("text/"))try(java.io.InputStream in=new java.io.FileInputStream(db.privateFile(f.id))){for(String line:new String(in.readNBytes(4096),java.nio.charset.StandardCharsets.UTF_8).split("\\R"))if(!line.isBlank()&&initial.size()<3)initial.add(line);}catch(Exception ignored){}}}
        editCard(existing,source,title,initial);
    }
    private void editCard(LocalCompanionStore.Card existing,String source,String defaultTitle,List<String> initial){
        LinearLayout form=ui.column();form.setPadding(ui.dp(20),ui.dp(10),ui.dp(20),ui.dp(12));
        EditText title=ui.field(form,tr("短标题","Short title"),"",false,0);if(existing!=null)title.setText(existing.title);else title.setText(defaultTitle);
        EditText[] lines=new EditText[3];for(int i=0;i<3;i++){lines[i]=ui.field(form,tr("要点 ","Line ")+(i+1),"",false,9);if(existing!=null&&existing.lines.size()>i)lines[i].setText(existing.lines.get(i));else if(existing==null&&i<initial.size())lines[i].setText(initial.get(i));}
        EditText order=ui.field(form,tr("排序（从小到大）","Order (low first)"),"0",false,9);order.setInputType(2);order.setText(existing==null?"0":""+existing.position);
        EditText hours=ui.field(form,tr("有效小时数（0 永久）","Hours valid (0 no expiry)"),"0",false,9);hours.setInputType(2);hours.setText(existing==null||existing.expiresUtc==0?"0":""+Math.max(1,(existing.expiresUtc-System.currentTimeMillis()/1000+3599)/3600));
        ScrollView sc=new ScrollView(a);sc.addView(form);
        AlertDialog d=new AlertDialog.Builder(a).setTitle(tr("编辑腕上卡片","Edit watch card")).setView(sc).setNegativeButton(tr("返回","Back"),null).setPositiveButton(tr("预览","Preview"),null).setNeutralButton(existing==null?tr("取消","Cancel"):tr("取消钉住","Remove"),(dlg,w)->{if(existing!=null){db.deleteCard(existing.id);a.sync();a.show();}}).create();
        d.setOnShowListener(v->d.getButton(-1).setOnClickListener(w->{
            try{List<String> texts=new ArrayList<>();for(EditText e:lines)if(!e.getText().toString().trim().isEmpty())texts.add(e.getText().toString().trim());String t=title.getText().toString().trim();int pos=Integer.parseInt(order.getText().toString());long h=Long.parseLong(hours.getText().toString());if(t.isBlank()||texts.isEmpty()||h<0||h>8760||pos<0||pos>255||t.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>64||texts.stream().anyMatch(x->x.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>96)){a.note(tr("请填写短标题与 1–3 条短要点","Enter a short title and 1–3 short lines"));return;}
                long exp=h==0?0:System.currentTimeMillis()/1000+h*3600;LinearLayout preview=ui.column();preview.setGravity(Gravity.CENTER);android.graphics.drawable.GradientDrawable round=ui.solid(0xff101828,150);round.setStroke(ui.dp(2),GlassUi.BLUE);preview.setBackground(round);preview.setPadding(ui.dp(24),ui.dp(28),ui.dp(24),ui.dp(28));ui.centered(preview,t,17,GlassUi.INK,600,0);for(String x:texts)ui.centered(preview,x,14,GlassUi.MUTED,450,8);
                LinearLayout wrap=ui.column();ui.center(wrap,preview,240,240,12);ui.centered(wrap,tr("排版示意 · 不发送原文件","Layout preview · original file stays local"),12,GlassUi.MUTED,400,12);
                new AlertDialog.Builder(a).setTitle(tr("确认钉到手表","Confirm watch pin")).setView(wrap).setNegativeButton(tr("继续编辑","Edit"),null).setPositiveButton(tr("确认发送","Confirm"),(q,z)->{try{db.saveCard(existing==null?null:existing.id,t,texts,pos,exp,existing==null?source:existing.sourceFileId);a.sync();d.dismiss();a.show();a.note(tr("已保存，等待手表版本回执","Saved; awaiting watch revision ACK"));}catch(Exception e){a.error(e);}}).show();
            }catch(Exception e){a.error(e);}
        }));d.show();
    }
    void reminder(LocalCompanionStore.Reminder current){
        LinearLayout form=ui.column();form.setPadding(ui.dp(20),ui.dp(10),ui.dp(20),ui.dp(15));EditText title=ui.field(form,tr("提醒内容","Reminder"),"",false,0);if(current!=null)title.setText(current.title);
        Calendar time=Calendar.getInstance();time.setTimeInMillis(current==null?System.currentTimeMillis()+3600000:current.dueUtc*1000);
        TextView value=ui.label(form,new Date(time.getTimeInMillis()).toString(),14,GlassUi.INK,450,12);
        Runnable update=()->value.setText(new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm",Locale.getDefault()).format(time.getTime()));
        ui.button(form,tr("选择日期","Choose date"),false,()->new DatePickerDialog(a,(v,y,m,d)->{time.set(y,m,d);update.run();},time.get(Calendar.YEAR),time.get(Calendar.MONTH),time.get(Calendar.DAY_OF_MONTH)).show(),10);
        if(current!=null)ui.button(form,tr("钉到手表","Pin to watch"),false,()->editCard(null,null,current.title,List.of(new java.text.SimpleDateFormat("MM-dd HH:mm",Locale.getDefault()).format(new Date(current.dueUtc*1000)))),6);
        ui.button(form,tr("选择时间","Choose time"),false,()->new TimePickerDialog(a,(v,h,m)->{time.set(Calendar.HOUR_OF_DAY,h);time.set(Calendar.MINUTE,m);time.set(Calendar.SECOND,0);update.run();},time.get(Calendar.HOUR_OF_DAY),time.get(Calendar.MINUTE),true).show(),6);update.run();
        AlertDialog d=new AlertDialog.Builder(a).setTitle(tr("本地提醒","Local reminder")).setView(form).setNegativeButton(tr("取消","Cancel"),null).setPositiveButton(tr("保存","Save"),null).setNeutralButton(current==null?tr("返回","Back"):tr("删除","Delete"),(x,z)->{if(current!=null){db.deleteReminder(current.id);LocalReminderReceiver.cancel(a,current.id);a.sync();a.show();}}).create();
        d.setOnShowListener(v->d.getButton(-1).setOnClickListener(w->{try{String id=db.saveReminder(current==null?null:current.id,title.getText().toString(),time.getTimeInMillis()/1000);LocalReminderReceiver.schedule(a,id,time.getTimeInMillis()/1000);if(a.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)!=PackageManager.PERMISSION_GRANTED)a.requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS},53);a.sync();d.dismiss();a.show();a.note(tr("已保存；手机通知需系统授权，手表等待同步。","Saved. Phone alerts require notification permission; watch sync pending."));}catch(Exception e){a.error(e);}}));d.show();
    }
    void allowlist(){
        List<ResolveInfo> apps=a.getPackageManager().queryIntentActivities(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER),0);Map<String,String> labels=new TreeMap<>();for(ResolveInfo info:apps)if(!a.getPackageName().equals(info.activityInfo.packageName))labels.put(info.activityInfo.packageName,info.loadLabel(a.getPackageManager()).toString());List<String> pkgs=new ArrayList<>(labels.keySet());String[] names=new String[pkgs.size()];boolean[] checked=new boolean[pkgs.size()];Set<String> selected=new HashSet<>(LocalWatchPolicy.selected(a));for(int i=0;i<pkgs.size();i++){names[i]=labels.get(pkgs.get(i));checked[i]=selected.contains(pkgs.get(i));}
        new AlertDialog.Builder(a).setTitle(tr("最多选择 12 个应用；仅来源","Select up to 12 apps · source only")).setMultiChoiceItems(names,checked,(d,i,on)->{if(on)selected.add(pkgs.get(i));else selected.remove(pkgs.get(i));}).setPositiveButton(tr("保存并开启","Save and enable"),(d,w)->{try{LocalWatchPolicy.configure(a,true,selected);a.show();}catch(Exception e){a.error(e);}}).setNeutralButton(tr("停止本地共享","Stop local sharing"),(d,w)->{LocalWatchPolicy.configure(a,false,selected.size()<=12?selected:LocalWatchPolicy.selected(a));a.show();}).setNegativeButton(tr("取消","Cancel"),null).show();
    }
    void settings(){
        a.header(tr("个人设置","Settings"),"RiOS Connect",true);
        LinearLayout c=ui.card(a.body,16,16);ui.eyebrow(c,tr("连接和隐私","LINK & PRIVACY"),GlassUi.BLUE,0);ui.rowLink(c,"gateway",tr("私人网关及电脑","Private Gateway & computer"),"",()->a.startActivity(new Intent(a,GatewayActivity.class)));ui.divider(c);ui.rowLink(c,"bell",tr("系统通知访问","Android notification access"),"",()->a.startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)));ui.divider(c);ui.rowLink(c,"shield",tr("应用通知白名单","App notification allowlist"),"",this::allowlist);ui.divider(c);ui.rowLink(c,"watch",tr("手表与解绑","Watch and unpair"),"",()->{a.tab="WATCH";a.detail="";a.show();});
        ui.button(c,tr("停止本地共享","Stop local sharing"),false,true,()->{LocalWatchPolicy.configure(a,false,LocalWatchPolicy.selected(a));LocalWatchPolicy.setFindPhone(a,false);BleCompanionService s=BleCompanionService.current;if(s!=null)s.disconnect();a.note(tr("已停止本地 BLE 共享","Local BLE sharing stopped"));},12);
        LinearLayout future=ui.card(a.body,16,16);ui.eyebrow(future,tr("模型和语音","MODEL & VOICE"),GlassUi.MUTED,0);ui.label(future,tr("首版不要求模型、语音或电脑。模型和语音接力将在下一阶段接入。","This version needs no model, voice service or computer. Model and voice handoff are planned for phase two."),14,GlassUi.MUTED,400,8);
    }
}
