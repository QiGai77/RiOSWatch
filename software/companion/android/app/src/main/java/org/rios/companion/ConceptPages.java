package org.rios.companion;

import android.app.Activity;
import android.content.Context;
import android.graphics.Color;
import android.os.SystemClock;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.widget.*;
import java.util.EnumMap;
import java.util.Locale;

/** The eight concept states plus an actual notification/request list. No session work here. */
final class ConceptPages {
    enum Page { DISCOVER, VERIFY, SHARE, SECURING, LINKED, HOME, PRIVACY, NOTICES }
    interface Actions {
        void navigate(Page page);
        void pairFromShare();
        void resumeBinding();
        void cancelPair();
        void chooseApps(boolean one);
        void askPermissions();
        void notificationSettings();
        void associateWatch();
        void removeAssociation();
        void removeBinding();
        void stopSync();
        void renew();
        void newCode();
    }
    final GlassUi ui;final Actions actions;final FrameLayout root,pages;final GlassUi.Aurora aurora;
    final LinearLayout inset;
    private final EnumMap<Page,View> screens=new EnumMap<>(Page.class);
    Page current=Page.DISCOVER;
    private Page privacyBack=Page.DISCOVER;
    EditText endpoint,pin,setup,apps,media,watchName;
    Switch noticeEnabled,mediaEnabled,mediaDetails,calls,callControl,renewable,remember;
    Button start,resumeBinding,removeBinding,renewButton,stopButton;
    TextView bindingInfo,noticeChoice,mediaChoice,discoverBinding,verifyCodeHint,secureText,linkedLease,linkedLatency;
    TextView homeBadge,homeTimer,homeLatency,homeTask,homeTaskSub,homePercent,homeNotices,homeMedia,homeApprovals;
    TextView privacyTimer,privacyLimit,noticeStatus;
    LinearLayout items;View homeResume,discoverPrivacy;
    ProgressBar privacyProgress;
    private boolean ready=false;
    ConceptPages(Activity activity,Actions actions){
        this.actions=actions;ui=new GlassUi(activity);
        root=new FrameLayout(activity);aurora=ui.aurora();root.addView(aurora,new FrameLayout.LayoutParams(-1,-1));
        inset=ui.column();root.addView(inset,new FrameLayout.LayoutParams(-1,-1));
        pages=new FrameLayout(activity);inset.addView(pages,new LinearLayout.LayoutParams(-1,0,1));
        apps=backingField(activity);media=backingField(activity);
        discover();verify();share();securing();linked();home();privacy();notices();
        show(Page.DISCOVER);
    }
    private EditText backingField(Context c){EditText e=new EditText(c);e.setSaveEnabled(false);return e;}
    private final class Screen {
        final LinearLayout shell,body,footer;
        Screen(Page page){
            shell=ui.column();shell.setPadding(ui.dp(24),ui.dp(10),ui.dp(24),ui.dp(10));shell.setVisibility(View.GONE);
            pages.addView(shell,new FrameLayout.LayoutParams(-1,-1));screens.put(page,shell);
            ScrollView scroll=new ScrollView(ui.context);scroll.setFillViewport(true);scroll.setClipToPadding(false);scroll.setVerticalScrollBarEnabled(false);
            scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);body=ui.column();body.setPadding(0,0,0,ui.dp(10));scroll.addView(body);
            shell.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));footer=ui.column();shell.addView(footer,new LinearLayout.LayoutParams(-1,-2));
        }
    }
    void show(Page p){
        if(p==Page.PRIVACY&&current!=Page.PRIVACY)privacyBack=current;
        current=p;aurora.setMode(p==Page.LINKED?2:p==Page.SECURING?1:0);for(Page k:screens.keySet())screens.get(k).setVisibility(k==p?View.VISIBLE:View.GONE);
    }
    private void step(LinearLayout p,int number,Page previous){
        LinearLayout row=ui.row();ui.add(p,row,44,0);
        LinearLayout back=ui.circularButton("back",()->actions.navigate(previous));back.setContentDescription("Back");row.addView(back,new LinearLayout.LayoutParams(ui.dp(38),ui.dp(38)));
        TextView mid=ui.text("Step "+number+" of 4",12,GlassUi.MUTED,500);mid.setGravity(Gravity.CENTER);row.addView(mid,new LinearLayout.LayoutParams(0,-2,1));
        row.addView(new View(ui.context),new LinearLayout.LayoutParams(ui.dp(38),ui.dp(38)));
        LinearLayout bar=ui.row();ui.add(p,bar,3,7);
        for(int i=1;i<=4;i++){View seg=new View(ui.context);seg.setBackground(ui.solid(i<=number?0xffe6e9f4:0x4c8799bd,2));LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,ui.dp(2),1);if(i>1)lp.leftMargin=ui.dp(4);bar.addView(seg,lp);}
    }
    private void spacer(LinearLayout root,int minimum){View flex=new View(ui.context);flex.setMinimumHeight(ui.dp(minimum));root.addView(flex,new LinearLayout.LayoutParams(-1,0,1));}
    private void discover(){
        Screen s=new Screen(Page.DISCOVER);spacer(s.body,12);
        ui.center(s.body,ui.watch(true,false,false),-1,300,0);spacer(s.body,14);
        ui.eyebrow(s.body,"RiOS WATCH  ·  PRIVATE LINK",GlassUi.MUTED,4);
        ui.label(s.body,"Connect your\nprivate gateway.",32,GlassUi.INK,460,12);
        ui.label(s.body,"Optional HTTPS authorization. Local Bluetooth works independently.",14,GlassUi.MUTED,400,12);
        discoverBinding=ui.label(s.body,"",12,GlassUi.MINT,500,12);
        ui.button(s.footer,"Connect Gateway",true,()->actions.navigate(Page.VERIFY),8);
        resumeBinding=ui.button(s.footer,"Resume remembered link",false,actions::resumeBinding,8);resumeBinding.setVisibility(View.GONE);
        ui.add(s.footer,ui.link("Use a setup code instead",()->actions.navigate(Page.VERIFY)),-2,1);
        discoverPrivacy=ui.link("Manage remembered device",()->actions.navigate(Page.PRIVACY));
        ui.add(s.footer,discoverPrivacy,-2,0);discoverPrivacy.setVisibility(View.GONE);
    }
    private void verify(){
        Screen s=new Screen(Page.VERIFY);step(s.body,2,Page.DISCOVER);
        ui.label(s.body,"Enter the code\nfrom your gateway.",28,GlassUi.INK,460,24);
        ui.label(s.body,"One use. Expires in 5 minutes.",13,GlassUi.MUTED,400,6);
        setup=ui.field(s.body,"SETUP CREDENTIAL","Paste full one-time code",true,22);
        LinearLayout steps=ui.row();ui.add(s.body,steps,8,7);final View[] parts=new View[6];
        for(int i=0;i<6;i++){View v=new View(ui.context);v.setBackground(ui.solid(0x42909fb9,5));LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,ui.dp(3),1);lp.leftMargin=i==0?0:ui.dp(4);steps.addView(v,lp);parts[i]=v;}
        verifyCodeHint=ui.label(s.body,"The full gateway credential is required.",12,GlassUi.MUTED,400,4);
        setup.addTextChangedListener(new TextWatcher(){
            @Override public void beforeTextChanged(CharSequence t,int a,int c,int f){}
            @Override public void onTextChanged(CharSequence t,int a,int b,int c){
                int n=t.length(),count=n==0?0:Math.min(6,(n*6+31)/32);
                for(int i=0;i<6;i++)parts[i].setBackground(ui.solid(i<count?GlassUi.BLUE:0x42909fb9,5));
                verifyCodeHint.setText(n==0?"The full gateway credential is required.":n+" characters entered · hidden");
            }
            @Override public void afterTextChanged(Editable e){}
        });
        ui.eyebrow(s.body,"GATEWAY",GlassUi.MUTED,23);
        LinearLayout card=ui.card(s.body,14,9);
        endpoint=ui.field(card,"Private HTTPS address","https://192.168.1.10:8765",false,0);
        ui.divider(card);
        pin=ui.field(card,"Certificate fingerprint · SHA-256","Paste the 64-character fingerprint",false,8);
        ui.label(card,"Certificate and code are checked during the secure handshake.",12,GlassUi.MUTED,400,9);
        ui.button(s.footer,"Continue",true,()->actions.navigate(Page.SHARE),8);
    }
    private void share(){
        Screen s=new Screen(Page.SHARE);step(s.body,4,Page.VERIFY);
        ui.label(s.body,"What should your\nwatch see?",28,GlassUi.INK,460,24);
        ui.label(s.body,"Everything starts off. Change it anytime by starting a new session.",13,GlassUi.MUTED,400,8);
        LinearLayout card=ui.card(s.body,14,22);
        noticeEnabled=ui.toggle();ui.toggleRow(card,"bell","Notifications","Alerts from selected apps. No titles or text.",noticeEnabled,()->actions.chooseApps(false));
        noticeChoice=ui.label(card,"Choose apps",12,GlassUi.BLUE,500,0);noticeChoice.setPadding(ui.dp(46),0,0,ui.dp(7));noticeChoice.setOnClickListener(v->actions.chooseApps(false));
        ui.divider(card);
        mediaEnabled=ui.toggle();ui.toggleRow(card,"music","Now playing","One player. You confirm each control.",mediaEnabled,()->actions.chooseApps(true));
        mediaChoice=ui.label(card,"Choose player",12,GlassUi.BLUE,500,0);mediaChoice.setPadding(ui.dp(46),0,0,ui.dp(7));mediaChoice.setOnClickListener(v->actions.chooseApps(true));
        ui.divider(card);
        calls=ui.toggle();ui.toggleRow(card,"call","Call status","Ringing or active. No numbers.",calls,null);ui.divider(card);
        callControl=ui.toggle();ui.toggleRow(card,"lock","Call control","Answer or end, confirmed on phone.",callControl,null);
        ui.label(s.body,"One-time codes are never shared. Every action asks first.",12,GlassUi.MUTED,400,13);
        LinearLayout advanced=ui.card(s.body,14,18);
        mediaDetails=ui.toggle();ui.toggleRow(advanced,"eye","Show track details","Title and artist, only if enabled.",mediaDetails,null);ui.divider(advanced);
        renewable=ui.toggle();ui.toggleRow(advanced,"refresh","Renew session","Only if authorized · maximum 6 hours.",renewable,null);ui.divider(advanced);
        remember=ui.toggle();ui.toggleRow(advanced,"key","Remember gateway","Owner approval required · up to 30 days.",remember,null);
        ui.button(s.body,"Android notification access",false,actions::notificationSettings,10);
        ui.button(s.body,"Grant selected system permissions",false,actions::askPermissions,8);
        ui.add(s.body,ui.link("Optional watch association & privacy settings",()->actions.navigate(Page.PRIVACY)),-2,6);
        start=ui.button(s.footer,"Done",true,actions::pairFromShare,8);
        // Selecting an app is an explicit opt-in; toggles nevertheless begin off.
        noticeEnabled.setOnCheckedChangeListener((b,on)->{if(on&&apps.length()==0)actions.chooseApps(false);});
        mediaEnabled.setOnCheckedChangeListener((b,on)->{if(on&&media.length()==0)actions.chooseApps(true);if(!on)mediaDetails.setChecked(false);});
        calls.setOnCheckedChangeListener((b,on)->{if(!on)callControl.setChecked(false);});
    }
    private void securing(){
        Screen s=new Screen(Page.SECURING);spacer(s.body,20);ui.center(s.body,ui.watch(true,true,false),-1,330,0);spacer(s.body,20);
        ui.centered(s.body,"Securing link",27,GlassUi.INK,460,12);
        secureText=ui.centered(s.body,"Checking certificate and code",14,GlassUi.MUTED,400,9);spacer(s.body,24);
        ui.centered(s.footer,"Waiting for the private gateway",13,GlassUi.MUTED,400,2);
        ui.add(s.footer,ui.link("Cancel",actions::cancelPair),-2,3);
    }
    private void linked(){
        Screen s=new Screen(Page.LINKED);spacer(s.body,15);ui.center(s.body,ui.watch(true,false,true),-1,290,0);spacer(s.body,22);
        ui.eyebrow(s.body,"LINKED",GlassUi.MINT,4);ui.label(s.body,"Gateway authorized.",30,GlassUi.INK,460,10);
        ui.label(s.body,"Your phone can relay only the authorized events during this session.",14,GlassUi.MUTED,400,9);
        LinearLayout card=ui.card(s.body,13,20);LinearLayout row=ui.row();ui.add(card,row,-2,0);
        linkedLease=metric(row,"—","session");linkedLatency=metric(row,"—","gateway RTT");metric(row,"TLS","private link");
        ui.button(s.footer,"Manage Gateway session",true,()->actions.navigate(Page.HOME),8);
    }
    private TextView metric(LinearLayout row,String value,String title){
        LinearLayout c=ui.column();c.setPadding(ui.dp(5),ui.dp(4),ui.dp(5),ui.dp(4));row.addView(c,new LinearLayout.LayoutParams(0,-2,1));
        TextView tv=ui.centered(c,value,22,GlassUi.INK,500,0);ui.centered(c,title,10,GlassUi.MUTED,400,4);return tv;
    }
    private void navigation(LinearLayout footer,int active){
        LinearLayout nav=ui.row();nav.setGravity(Gravity.CENTER);nav.setPadding(ui.dp(5),ui.dp(5),ui.dp(5),ui.dp(5));nav.setBackground(ui.glassPill(34));
        ui.center(footer,nav,210,56,4);
        String[] icons={"home","bell","shield"};String[] names={"Home","Notifications","Privacy"};Page[] dest={Page.HOME,Page.NOTICES,Page.PRIVACY};
        for(int i=0;i<3;i++){
            int n=i;LinearLayout cell=ui.iconCircle(icons[i],i==active?GlassUi.INK:GlassUi.MUTED,i==active);
            LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,-1,1);lp.setMargins(ui.dp(3),0,ui.dp(3),0);nav.addView(cell,lp);
            if(i!=active)cell.setBackground(null);cell.setContentDescription(names[i]);cell.setSelected(i==active);
            cell.setFocusable(true);cell.setOnClickListener(v->actions.navigate(dest[n]));
        }
    }
    private void home(){
        Screen s=new Screen(Page.HOME);
        LinearLayout header=ui.row();ui.add(s.body,header,-2,5);
        LinearLayout h=ui.column();header.addView(h,new LinearLayout.LayoutParams(0,-2,1));
        int hour=java.util.Calendar.getInstance().get(java.util.Calendar.HOUR_OF_DAY);ui.label(h,hour<12?"Good morning":hour<18?"Good afternoon":"Good evening",13,GlassUi.MUTED,400,0);ui.label(h,"Gateway",32,GlassUi.INK,450,8);
        LinearLayout settings=ui.circularButton("sliders",()->actions.navigate(Page.PRIVACY));settings.setContentDescription("Privacy and settings");header.addView(settings,new LinearLayout.LayoutParams(ui.dp(44),ui.dp(44)));
        LinearLayout device=ui.row();ui.add(s.body,device,-2,18);
        device.addView(ui.watch(false,false,false),new LinearLayout.LayoutParams(ui.dp(157),ui.dp(157)));
        LinearLayout read=ui.column();LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(0,-2,1);lp.leftMargin=ui.dp(14);device.addView(read,lp);
        homeBadge=ui.label(read,"○  Not linked",13,GlassUi.MUTED,500,0);
        homeTimer=ui.label(read,"—:—",45,GlassUi.INK,400,4);
        ui.label(read,"left in session",12,GlassUi.MUTED,400,4);
        homeLatency=ui.label(read,"Gateway RTT —",12,GlassUi.MUTED,400,10);
        LinearLayout task=ui.card(s.body,14,20);LinearLayout taskTop=ui.row();ui.add(task,taskTop,-2,0);
        taskTop.addView(ui.iconCircle("spark",GlassUi.INK,false),new LinearLayout.LayoutParams(ui.dp(34),ui.dp(34)));
        LinearLayout copy=ui.column();LinearLayout.LayoutParams cp=new LinearLayout.LayoutParams(0,-2,1);cp.leftMargin=ui.dp(12);taskTop.addView(copy,cp);
        homeTask=ui.label(copy,"No active session",15,GlassUi.INK,500,0);
        homeTaskSub=ui.label(copy,"Connect to your gateway",12,GlassUi.MUTED,400,3);
        homePercent=ui.text("—",22,GlassUi.INK,450);taskTop.addView(homePercent);
        ui.add(task,ui.wave(),18,10);
        LinearLayout summary=ui.card(s.body,13,12);
        homeNotices=ui.rowLink(summary,"bell","Notifications","Off",()->actions.navigate(Page.NOTICES));ui.divider(summary);
        homeMedia=ui.rowLink(summary,"music","Now playing","Off",()->actions.navigate(Page.NOTICES));ui.divider(summary);
        homeApprovals=ui.rowLink(summary,"shield","Pending approvals","—",()->actions.navigate(Page.NOTICES));
        homeResume=ui.button(s.body,"Connect to gateway",true,()->actions.navigate(Page.DISCOVER),17);
        navigation(s.footer,0);
    }
    private void notices(){
        Screen s=new Screen(Page.NOTICES);
        ui.label(s.body,"Notifications",30,GlassUi.INK,450,8);
        noticeStatus=ui.label(s.body,"Only selected phone events appear here.",13,GlassUi.MUTED,400,8);
        items=ui.column();ui.add(s.body,items,-2,12);navigation(s.footer,1);
    }
    private void privacy(){
        Screen s=new Screen(Page.PRIVACY);
        LinearLayout back=ui.circularButton("back",()->actions.navigate(privacyBack));back.setContentDescription("Back");
        s.body.addView(back,new LinearLayout.LayoutParams(ui.dp(38),ui.dp(38)));
        ui.label(s.body,"Privacy",31,GlassUi.INK,450,19);
        LinearLayout session=ui.card(s.body,16,21);
        LinearLayout top=ui.row();ui.add(session,top,-2,0);TextView tag=ui.text("SESSION",10,GlassUi.MUTED,500);tag.setLetterSpacing(.15f);top.addView(tag,new LinearLayout.LayoutParams(0,-2,1));
        privacyLimit=ui.text("finite session",11,GlassUi.MUTED,400);top.addView(privacyLimit);
        privacyTimer=ui.label(session,"—:—",44,GlassUi.INK,400,13);
        privacyProgress=new ProgressBar(ui.context,null,android.R.attr.progressBarStyleHorizontal);privacyProgress.setMax(900);privacyProgress.setProgressTintList(android.content.res.ColorStateList.valueOf(GlassUi.LILAC));privacyProgress.setProgressBackgroundTintList(android.content.res.ColorStateList.valueOf(0x488b94a9));ui.add(session,privacyProgress,5,14);
        LinearLayout actionsRow=ui.row();ui.add(session,actionsRow,-2,12);
        LinearLayout left=ui.column(),right=ui.column();LinearLayout.LayoutParams l=new LinearLayout.LayoutParams(0,-2,1);l.rightMargin=ui.dp(4);actionsRow.addView(left,l);LinearLayout.LayoutParams r=new LinearLayout.LayoutParams(0,-2,1);r.leftMargin=ui.dp(4);actionsRow.addView(right,r);
        renewButton=ui.button(left,"Renew",false,actions::renew,0);stopButton=ui.button(right,"Stop sync",false,actions::stopSync,0);
        LinearLayout security=ui.card(s.body,13,14);
        ui.rowLink(security,"key","Session keys in memory","✓",null);ui.divider(security);
        Switch preview=ui.toggle();preview.setChecked(true);preview.setEnabled(false);ui.toggleRow(security,"eye","Preview before sharing","Always required",preview,null);ui.divider(security);
        ui.rowLink(security,"refresh","New setup code","",actions::newCode);
        LinearLayout binding=ui.card(s.body,14,15);ui.label(binding,"Trusted device",19,GlassUi.INK,500,0);
        bindingInfo=ui.label(binding,"No remembered gateway",12,GlassUi.MUTED,400,8);
        removeBinding=ui.button(s.footer,"Revoke Gateway authorization",false,true,actions::removeBinding,8);
        LinearLayout system=ui.card(s.body,14,15);
        ui.label(system,"Android permissions",19,GlassUi.INK,500,0);
        ui.button(system,"Notification access",false,actions::notificationSettings,10);
        ui.button(system,"Grant selected permissions",false,actions::askPermissions,8);
        ui.button(system,"Manage local watch pairing",false,actions::associateWatch,10);
    }
    private String appLabel(String pkg){try{android.content.pm.PackageManager pm=ui.context.getPackageManager();return pm.getApplicationLabel(pm.getApplicationInfo(pkg,0)).toString();}catch(android.content.pm.PackageManager.NameNotFoundException e){return pkg;}}
    static String timer(long ms){long sec=Math.max(0,ms/1000);return String.format(Locale.US,"%02d:%02d",sec/60,sec%60);}
    void update(PhoneSession s, String remembered, boolean removing){
        boolean active=s!=null&&s.isActive();ready=active&&s.ready();
        boolean bound=!remembered.isEmpty();
        resumeBinding.setVisibility(bound?View.VISIBLE:View.GONE);resumeBinding.setEnabled(bound&&!active&&!removing);discoverPrivacy.setVisibility(bound?View.VISIBLE:View.GONE);
        discoverBinding.setText(bound?"Remembered gateway · owner confirmation required":"");
        start.setEnabled(!active&&!removing);
        removeBinding.setEnabled(bound&&!removing&&(!active||ready));remember.setEnabled(!bound&&!active&&!removing);
        bindingInfo.setText(bound?"Remembered gateway\n"+remembered:"No remembered gateway");
        int selectedCount=apps.length()==0?0:apps.getText().toString().split(",").length;
        noticeChoice.setText(selectedCount>0?selectedCount+" selected · change":"Choose apps");
        mediaChoice.setText(media.length()>0?"Selected: "+appLabel(media.getText().toString()):"Choose player");
        long remaining=active?s.remainingMs():0;
        long rtt=ready?s.gatewayRttMs():-1;
        String t=timer(remaining);String rttText=rtt<0?"—":rtt+" ms";
        int pending=ready?s.commands().length():0;
        homeBadge.setText(ready?"●  Linked":active?"○  Connecting":"○  Not linked");homeBadge.setTextColor(ready?GlassUi.MINT:GlassUi.MUTED);
        homeTimer.setText(active&&remaining>0?t:"—:—");homeLatency.setText("Gateway RTT "+rttText);
        homeTask.setText(ready?"RiOS sync is active":active?"Securing link":"No active session");
        homeTaskSub.setText(active&&s.resultNeedsReview()?"Result unconfirmed · check phone":ready?"Session time remaining":"Your gateway controls the link");
        homePercent.setText(remaining>0?Math.min(100,(remaining*100+899999)/900000)+"%":"—");
        homeNotices.setText(ready?s.configuredAppCount()+" apps":"Off");
        homeMedia.setText(ready&&s.configuredMediaPackage()!=null?appLabel(s.configuredMediaPackage()):"Off");
        homeApprovals.setText(ready?pending+" pending":"—");
        homeResume.setVisibility(active?View.GONE:View.VISIBLE);
        linkedLease.setText(t);linkedLatency.setText(rttText);
        privacyTimer.setText(remaining>0?t+"  of 15:00":"—:—");
        privacyLimit.setText(active&&s.isRenewable()?"renews up to 6 h":"finite session");
        privacyProgress.setProgress((int)Math.min(900,remaining/1000));
        renewButton.setEnabled(ready&&s.canRequestRenewal());stopButton.setEnabled(active);
        noticeStatus.setText(ready?"Selected phone events and requests.":active?"Link is not ready yet.":"Connect your watch to see selected events.");
    }
}
