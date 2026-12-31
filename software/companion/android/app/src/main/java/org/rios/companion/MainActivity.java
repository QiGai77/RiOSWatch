package org.rios.companion;

import android.app.*;
import android.content.*;
import android.net.Uri;
import android.os.*;
import android.provider.MediaStore;
import android.view.*;
import android.widget.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.Consumer;

/** Native four-destination shell. Local work never requires pairing, Gateway or a model. */
public final class MainActivity extends Activity {
    GlassUi ui; LocalCompanionStore store; LinearLayout shell,body,composer,nav;
    FrameLayout root; ScrollView scroll; EditText input; TextView linkStatus;
    final Handler timer=new Handler(Looper.getMainLooper());
    final ExecutorService io=Executors.newSingleThreadExecutor();
    String tab="RIO",detail="",pendingTask="",pendingFile="",runningTask="",composerDraft="",homeTaskId="";
    Uri camera; Intent incoming; WatchPages watch; TaskFilePages work;
    private static final int PICK=20,CAMERA=21,EXPORT=22;
    final Runnable tick=new Runnable(){public void run(){
        if(linkStatus!=null){BleCompanionClient.State s=BleCompanionService.snapshot(MainActivity.this);linkStatus.setText(s.ready()?"●  "+tr("手表已连","Watch connected"):"○  "+tr("仅手机","Phone only"));linkStatus.setTextColor(s.ready()?GlassUi.MINT:GlassUi.MUTED);}
        if("WATCH".equals(tab)&&detail.isEmpty())watch.refreshStatus();
        if("RIO".equals(tab)&&detail.isEmpty()&&input!=null&&!input.hasFocus()&&input.getText().length()==0){
            String now=priorityId();if(!now.equals(homeTaskId))show();
        }
        timer.postDelayed(this,1400);
    }};
    String tr(String cn,String en){return "zh".equals(Locale.getDefault().getLanguage())?cn:en;}
    @Override public void onCreate(Bundle b){
        super.onCreate(b); ui=new GlassUi(this);store=new LocalCompanionStore(this);
        watch=new WatchPages(this);work=new TaskFilePages(this);
        if(b!=null){tab=b.getString("tab","RIO");detail=b.getString("detail","");pendingTask=b.getString("pendingTask","");pendingFile=b.getString("pendingFile","");camera=b.getParcelable("camera",Uri.class);}
        getWindow().setStatusBarColor(android.graphics.Color.TRANSPARENT);
        getWindow().setNavigationBarColor(android.graphics.Color.TRANSPARENT);
        getWindow().setDecorFitsSystemWindows(false);getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        root=new FrameLayout(this);root.addView(ui.aurora(),new FrameLayout.LayoutParams(-1,-1));
        shell=ui.column();root.addView(shell,new FrameLayout.LayoutParams(-1,-1));
        root.setOnApplyWindowInsetsListener((v,insets)->{
            android.graphics.Insets s=insets.getInsets(WindowInsets.Type.systemBars()|WindowInsets.Type.displayCutout());
            android.graphics.Insets k=insets.getInsets(WindowInsets.Type.ime());
            shell.setPadding(s.left+ui.dp(20),s.top+ui.dp(12),s.right+ui.dp(20),Math.max(s.bottom,k.bottom)+ui.dp(8));
            if(nav!=null)nav.setVisibility(k.bottom>s.bottom?View.GONE:View.VISIBLE);
            return insets;
        });
        setContentView(root);WindowInsetsController controller=getWindow().getInsetsController();if(controller!=null)controller.setSystemBarsAppearance(0,WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS|WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);root.requestApplyInsets();show();handle(getIntent());getOnBackInvokedDispatcher().registerOnBackInvokedCallback(android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT,this::onBackPressed);
    }
    @Override protected void onSaveInstanceState(Bundle b){super.onSaveInstanceState(b);b.putString("tab",tab);b.putString("detail",detail);b.putString("pendingTask",pendingTask);b.putString("pendingFile",pendingFile);b.putParcelable("camera",camera);b.putString("input",input==null?composerDraft:input.getText().toString());}
    @Override protected void onRestoreInstanceState(Bundle b){super.onRestoreInstanceState(b);composerDraft=b.getString("input","");if(input!=null)input.setText(composerDraft);}
    @Override protected void onResume(){super.onResume();timer.removeCallbacks(tick);timer.post(tick);}
    @Override protected void onPause(){super.onPause();timer.removeCallbacks(tick);}
    @Override protected void onDestroy(){timer.removeCallbacksAndMessages(null);io.execute(store::close);io.shutdown();super.onDestroy();}
    @Override protected void onNewIntent(Intent i){super.onNewIntent(i);setIntent(i);handle(i);}
    void handle(Intent i){
        if(i==null)return;if(i.getBooleanExtra("show_watch",false)){tab="WATCH";detail="";i.removeExtra("show_watch");show();return;}String id=i.getStringExtra("task_id");
        if(id!=null&&id.matches("[0-9a-f]{32}")&&store.getTask(id)!=null){openTask(id);i.removeExtra("task_id");return;}
        if(Intent.ACTION_SEND.equals(i.getAction())||Intent.ACTION_SEND_MULTIPLE.equals(i.getAction())){
            incoming=i;chooseTask(tr("把分享内容添加到","Add shared material to"),this::importShared);
        }
    }
    void show(){
        if(isDestroyed()||isFinishing())return;
        if(input!=null)composerDraft=input.getText().toString();input=null;linkStatus=null;
        shell.removeAllViews();scroll=new ScrollView(this);scroll.setFillViewport(false);scroll.setClipToPadding(false);scroll.setVerticalScrollBarEnabled(false);
        body=ui.column();body.setPadding(0,0,0,ui.dp(12));scroll.addView(body);shell.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        if(detail.startsWith("task:"))work.task(detail.substring(5));else if(detail.startsWith("file:"))work.file(detail.substring(5));else if("settings".equals(detail))watch.settings();
        else if("Tasks".equals(tab))work.tasks();else if("Files".equals(tab))work.files();else if("WATCH".equals(tab))watch.page();else home();
        if(input!=null&&!composerDraft.isEmpty())input.setText(composerDraft);
        nav=ui.row();nav.setGravity(Gravity.CENTER);nav.setPadding(ui.dp(5),ui.dp(5),ui.dp(5),ui.dp(5));nav.setBackground(ui.glassPill(34));
        for(String[] item:new String[][]{{"RIO","spark", "RIO"},{"Tasks","list",tr("任务","Tasks")},{"Files","folder",tr("文件","Files")},{"WATCH","watch",tr("手表","Watch")}}){
            LinearLayout b=ui.column();b.setGravity(Gravity.CENTER);b.setMinimumHeight(ui.dp(54));if(tab.equals(item[0])&&detail.isEmpty())b.setBackground(ui.solid(0x656485a0,26));
            ui.center(b,ui.icon(item[1],tab.equals(item[0])?GlassUi.INK:GlassUi.MUTED),22,22,0);ui.centered(b,item[2],11,GlassUi.INK,500,3);
            b.setContentDescription(item[2]);b.setFocusable(true);b.setOnClickListener(v->{tab=item[0];detail="";show();});nav.addView(b,new LinearLayout.LayoutParams(0,-2,1));
        }
        ui.add(shell,nav,-2,8);
    }
    void header(String title,String subtitle,boolean back){
        LinearLayout row=ui.row();ui.add(body,row,-2,0);
        if(back){LinearLayout b=ui.circularButton("back",()->{detail="";show();});b.setContentDescription(tr("返回","Back"));row.addView(b,new LinearLayout.LayoutParams(ui.dp(42),ui.dp(42)));}
        LinearLayout words=ui.column();LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,-2,1);lp.leftMargin=ui.dp(back?10:0);row.addView(words,lp);
        if(!subtitle.isEmpty())ui.label(words,subtitle,13,GlassUi.MUTED,450,0);
        ui.label(words,title,back?27:34,GlassUi.INK,430,4);
        if(!back){LinearLayout s=ui.circularButton("person",()->{detail="settings";show();});s.setContentDescription(tr("个人设置","Settings"));row.addView(s,new LinearLayout.LayoutParams(ui.dp(44),ui.dp(44)));}
    }
    boolean gatewayApproval(){PhoneSession s=PhoneSyncService.session;return s!=null&&s.ready()&&s.commands().length()>0;}
    String priorityId(){if(gatewayApproval())return "gateway-approval";for(LocalCompanionStore.Task t:store.listTasks())if("awaiting_material".equals(t.state)||"draft".equals(t.state))return t.id;return "";}
    void home(){
        header("RIO",tr("你的随身助理","Your personal companion"),false);
        linkStatus=ui.label(body,"",12,GlassUi.MUTED,500,9);tickStatus();
        LocalCompanionStore.Task priority=null;
        for(LocalCompanionStore.Task t:store.listTasks())if("awaiting_material".equals(t.state)||"draft".equals(t.state)){priority=t;break;}
        homeTaskId=priorityId();if("gateway-approval".equals(homeTaskId)){LinearLayout c=ui.card(body,20,22);ui.eyebrow(c,tr("待授权","APPROVAL REQUIRED"),GlassUi.LILAC,0);ui.label(c,tr("网关请求你的确认","Gateway needs your approval"),24,GlassUi.INK,500,8);ui.label(c,tr("未经确认不会执行。","Nothing executes without confirmation."),14,GlassUi.MUTED,400,7);ui.button(c,tr("查看实际请求","Review request"),true,()->startActivity(new Intent(this,GatewayActivity.class)),16);}else if(priority!=null){final LocalCompanionStore.Task t=priority;LinearLayout c=ui.card(body,20,22);ui.eyebrow(c,tr("接着做","CONTINUE"),GlassUi.BLUE,0);ui.label(c,t.title,25,GlassUi.INK,500,8);ui.label(c,work.state(t),14,GlassUi.MUTED,400,7);ui.button(c,tr("继续这件事","Continue task"),true,()->openTask(t.id),16);}
        else{
            FrameLayout halo=new FrameLayout(this);View seed=ui.seed();
            android.graphics.drawable.GradientDrawable g=new android.graphics.drawable.GradientDrawable();g.setShape(1);g.setGradientType(1);g.setGradientRadius(ui.dp(98));g.setColors(new int[]{0x55486ab2,0x0036578c});halo.setBackground(g);
            FrameLayout.LayoutParams s=new FrameLayout.LayoutParams(ui.dp(116),ui.dp(116),Gravity.CENTER);halo.addView(seed,s);ui.center(body,halo,210,210,5);ui.centered(body,tr("今天想做什么？","What shall we do today?"),27,GlassUi.INK,450,0);ui.centered(body,tr("先记录，再决定交给谁。","Capture first. Decide what runs next."),14,GlassUi.MUTED,400,9);
        }
        LinearLayout shortcuts=ui.card(body,15,20);ui.rowLink(shortcuts,"list",tr("新建实验记录","New experiment"),"",()->openTask(store.createExperiment(tr("实验记录","Experiment")).id));ui.divider(shortcuts);ui.rowLink(shortcuts,"bell",tr("创建提醒","New reminder"),"",()->watch.reminder(null));ui.divider(shortcuts);ui.rowLink(shortcuts,"watch",tr("钉到手表","Pin to watch"),"",()->watch.card(null,null));
        composer=ui.column();composer.setPadding(ui.dp(14),ui.dp(5),ui.dp(14),ui.dp(8));composer.setBackground(ui.glassPill(30));
        input=ui.field(composer,tr("记录或指令","Note or instruction"),tr("告诉 RIO…","Tell RIO…"),false,5);input.setSingleLine(false);input.setMaxLines(3);
        ui.button(composer,tr("保存为任务","Save as task"),true,()->{String msg=input.getText().toString().trim();if(msg.isEmpty())return;String title=msg.length()>30?msg.substring(0,30):msg;try{LocalCompanionStore.Task created=store.createTask(title,msg,"phone");input.setText("");composerDraft="";openTask(created.id);}catch(Exception e){error(e);}},6);
        LinearLayout actions=ui.row();ui.add(composer,actions,-2,4);
        small(actions,tr("拍照","Photo"),()->chooseTask(tr("照片添加到","Add photo to"),this::capture));
        small(actions,tr("附件","Attachment"),()->chooseTask(tr("附件添加到","Add attachment to"),this::pick));
        small(actions,tr("语音","Voice"),()->note(tr("语音接力将在第二阶段开放，目前可输入文字。","Voice handoff is phase two. Use text for now.")));
        ui.add(shell,composer,-2,0);
    }
    void small(LinearLayout row,String label,Runnable r){TextView v=ui.text(label,13,GlassUi.BLUE,500);v.setGravity(Gravity.CENTER);v.setMinHeight(ui.dp(44));v.setFocusable(true);v.setOnClickListener(w->r.run());row.addView(v,new LinearLayout.LayoutParams(0,-2,1));}
    void tickStatus(){BleCompanionClient.State s=BleCompanionService.snapshot(this);linkStatus.setText(s.ready()?"●  "+tr("手表已连","Watch connected"):"○  "+tr("仅手机","Phone only"));}
    void openTask(String id){tab="Tasks";detail="task:"+id;show();}
    void openFile(String id){tab="Files";detail="file:"+id;show();}
    void note(String s){Toast.makeText(this,s,Toast.LENGTH_LONG).show();}
    void error(Exception e){note(tr("操作未完成：","Not completed: ")+(e.getMessage()==null?e.getClass().getSimpleName():e.getMessage()));}
    void chooseTask(String title,Consumer<String> done){
        List<LocalCompanionStore.Task> tasks=store.listTasks();ArrayList<String> labels=new ArrayList<>();labels.add(tr("新建任务","Create new task"));for(LocalCompanionStore.Task t:tasks)labels.add(t.title);
        new AlertDialog.Builder(this).setTitle(title).setItems(labels.toArray(new String[0]),(d,n)->{
            String id=n==0?store.createTask(tr("新任务","New task"),"","phone").id:tasks.get(n-1).id;done.accept(id);
        }).setNegativeButton(tr("取消","Cancel"),null).show();
    }
    void pick(String id){pendingTask=id;startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*").addCategory(Intent.CATEGORY_OPENABLE),PICK);}
    void capture(String id){try{camera=CaptureProvider.create(this);pendingTask=id;Intent i=new Intent(MediaStore.ACTION_IMAGE_CAPTURE).putExtra(MediaStore.EXTRA_OUTPUT,camera).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_WRITE_URI_PERMISSION);i.setClipData(ClipData.newRawUri("RIO photo",camera));startActivityForResult(i,CAMERA);}catch(Exception e){if(camera!=null)CaptureProvider.remove(this,camera);camera=null;error(e);}}
    void export(LocalCompanionStore.FileEntry f){pendingFile=f.id;startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT).setType(f.mime).putExtra(Intent.EXTRA_TITLE,f.name).addCategory(Intent.CATEGORY_OPENABLE),EXPORT);}
    void importShared(String id){
        Intent i=incoming;incoming=null;if(i==null)return;i.setAction(null);
        ArrayList<Uri> uris=i.getParcelableArrayListExtra(Intent.EXTRA_STREAM,Uri.class);if(uris==null){uris=new ArrayList<>();Uri u=i.getParcelableExtra(Intent.EXTRA_STREAM,Uri.class);if(u!=null)uris.add(u);}
        final ArrayList<Uri> list=uris;CharSequence shared=i.getCharSequenceExtra(Intent.EXTRA_TEXT);String txt=shared==null?null:shared.toString();if(list.size()>16){note(tr("一次最多导入16个文件","Import up to 16 files at once"));return;}
        io.execute(()->{try{if(txt!=null&&!txt.isBlank())store.importText(id,tr("分享文字","Shared text"),txt);for(Uri u:list)store.importAttachment(id,u);runOnUiThread(()->openTask(id));}catch(Exception e){runOnUiThread(()->error(e));}});
    }
    @Override protected void onActivityResult(int code,int result,Intent data){
        super.onActivityResult(code,result,data);if(watch.activityResult(code,result,data))return;
        if(code==CAMERA){Uri u=camera;camera=null;if(u!=null){revokeUriPermission(u,Intent.FLAG_GRANT_READ_URI_PERMISSION|Intent.FLAG_GRANT_WRITE_URI_PERMISSION);if(result==RESULT_OK&&CaptureProvider.hasImage(this,u))importUri(pendingTask,u,true);else {CaptureProvider.remove(this,u);if(result==RESULT_OK)note(tr("相机未返回可用照片，请重新拍摄或选择原始图片。","Camera did not return a usable photo. Retake or select the original image."));}}return;}
        if(result!=RESULT_OK||data==null||data.getData()==null)return;
        if(code==PICK)importUri(pendingTask,data.getData(),false);
        if(code==EXPORT){String id=pendingFile;Uri u=data.getData();io.execute(()->{try{store.exportFile(id,u);runOnUiThread(()->note(tr("已导出","Exported")));}catch(Exception e){runOnUiThread(()->error(e));}});}
    }
    void importUri(String id,Uri u,boolean capture){io.execute(()->{try{store.importAttachment(id,u);runOnUiThread(()->openTask(id));}catch(Exception e){runOnUiThread(()->error(e));}finally{if(capture)CaptureProvider.remove(this,u);}});}
    void sync(){BleCompanionService s=BleCompanionService.current;if(s!=null)s.drain();}
    @Override public void onRequestPermissionsResult(int r,String[] p,int[] g){super.onRequestPermissionsResult(r,p,g);watch.permissionResult(r);}
    @Override public void onBackPressed(){if(!detail.isEmpty()){detail="";show();}else if(!"RIO".equals(tab)){tab="RIO";show();}else super.onBackPressed();}
}
