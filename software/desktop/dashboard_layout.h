// Native dashboard reference coordinates. Implements dynamic card layout, never a screenshot.
enum DashCard {DC_PAIR,DC_GATEWAY,DC_DEVICES,DC_AGENT,DC_QUEUE,DC_APPROVAL,DC_TELEMETRY,DC_PROGRESS,DC_FILES,DC_LOG,DC_COUNT};
constexpr unsigned ALL_CARDS=(1u<<DC_COUNT)-1;
unsigned cards=ALL_CARDS;bool customize=false;int gesture=0;int exp_battery=78,exp_heart=72;bool exp_gps=true;
int watchX=408,watchY=142;float centerX=641;
int frame_fps=0;uint64_t fps_frame=0;ULONGLONG fps_time=0;
HANDLE alltest_proc=nullptr;fs::path alltest_root;std::wstring alltest_summary=tr(L"Run isolated regression");bool alltest_mode=false;
struct HistoryRow {std::wstring stamp,kind,desc;};
std::vector<HistoryRow> history;
const wchar_t* card_names[]={L"Pair a watch",L"Gateway",L"Devices",L"Agent",L"Task queue",L"Approvals",L"Experiment controls",L"Task progress",L"File preview",L"Operation log"};
enum { CUSTOMIZE=400,TOGGLE_BASE=410,RESET_CARDS=425,CLOSE_CUSTOM=426,ALLTEST=430,OPEN_REPORT,SCREENSHOT,OPEN_RESULT_FILES,PAIR,HOME_KEY,GEST_TAP,GEST_SWIPE,GEST_HOLD,GEST_VOICE,BAT_DOWN,BAT_UP,HR_DOWN,HR_UP,GPS_TOGGLE,CONTROLS,LANGUAGE_TOGGLE=460 };
bool visible(DashCard c){return (cards&(1u<<int(c)))!=0;}
void save_cards(){
 try{auto f=data_root/L"desktop-layout.json",tmp=data_root/L"desktop-layout.tmp";std::ofstream out(tmp,std::ios::trunc);out<<json{{"version",1},{"cards",cards},{"language",desktop_zh?"zh":"en"}}.dump(2);out.close();if(out)MoveFileExW(tmp.c_str(),f.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);}catch(...){}
}
void load_cards(){try{std::ifstream f(data_root/L"desktop-layout.json");if(f){json j;f>>j;if(j.value("version",0)==1){cards=j.value("cards",ALL_CARDS)&ALL_CARDS;desktop_zh=j.value("language",std::string("zh"))!="en";}}}catch(...){cards=ALL_CARDS;}}
void apply_locale(){
 rio_ui_i18n::set(desktop_zh);
 auto prefs=rio_app_get_daily_settings();auto wanted=uint8_t(desktop_zh?0:1);
 if(prefs.language!=wanted){prefs.language=wanted;rio_app_set_daily_settings(prefs);}
 // Even when profile language was already the target, changing the host presentation requires a repaint.
 if(hwnd)InvalidateRect(hwnd,nullptr,FALSE);
}
void note(const std::wstring&kind,const std::wstring&desc){
 std::time_t now=std::time(nullptr);auto t=std::localtime(&now);wchar_t stamp[16]{};if(t)std::wcsftime(stamp,16,L"%H:%M:%S",t);
 history.push_back({stamp,kind,desc});if(history.size()>40)history.erase(history.begin());
}
void observe(){
 const auto*m=rio_app_model();static bool lastOnline=false,lastRemote=false,lastApproval=false,lastPC=false;static std::string lastMode;static std::array<std::pair<uint32_t,int>,RIO_MAX_TASKS> old{};
 if(m->online!=lastOnline){note(tr(L"gateway"),m->online?tr(L"Authenticated connection"):tr(L"Disconnected"));lastOnline=m->online;}
 if(remote_active!=lastRemote){note(tr(L"bridge"),remote_active?tr(L"Public TLS verified"):tr(L"Relay disconnected"));lastRemote=remote_active;}
 if(m->approval_valid!=lastApproval){note(tr(L"approval"),m->approval_valid?tr(L"Watch review requested"):tr(L"Watch review resolved"));lastApproval=m->approval_valid;if(lastApproval)customize=false;}
 bool pc=pending_review.is_object();if(pc!=lastPC){note(tr(L"approval"),pc?tr(L"Independent PC review"):tr(L"PC review resolved"));lastPC=pc;if(lastPC)customize=false;}
 for(unsigned i=0;i<m->task_count;++i){auto&t=m->tasks[i];if(old[i].first!=t.id||old[i].second!=t.state){note(tr(L"task"),wide(t.title)+L" · "+task_state(t));old[i]={t.id,t.state};}}
 for(unsigned i=m->task_count;i<RIO_MAX_TASKS;++i)old[i]={};
 auto mode=running?(synthetic?"experiment":"live"):"stopped";if(lastMode!=mode){note(tr(L"session"),running?(synthetic?tr(L"Experiment"):tr(L"Live")):tr(L"Gateway stopped"));lastMode=mode;}
 auto nowT=GetTickCount64();if(nowT-fps_time>=1000){auto f=rio_host::flush_count();frame_fps=int((f-fps_frame)*1000/std::max<ULONGLONG>(1,nowT-fps_time));fps_frame=f;fps_time=nowT;}
 if(alltest_proc&&WaitForSingleObject(alltest_proc,0)==WAIT_OBJECT_0){
   DWORD ec=1;GetExitCodeProcess(alltest_proc,&ec);CloseHandle(alltest_proc);alltest_proc=nullptr;
   try{std::ifstream in(alltest_root/L"alltest.json");json j;in>>j;alltest_summary=std::to_wstring(j.value("passed",0))+tr(L" pass · ")+std::to_wstring(j.value("failed",0))+tr(L" fail · ")+std::to_wstring(j.value("skipped",0))+tr(L" skipped");}catch(...){alltest_summary=ec?tr(L"Test failed · inspect report"):tr(L"Test finished");}
   note(tr(L"alltest"),alltest_summary);InvalidateRect(hwnd,nullptr,FALSE);
 }
}
void launch_alltest(){
 if(alltest_proc||alltest_mode)return;
 wchar_t name[32]{};swprintf(name,32,L"run-%llu",GetTickCount64());alltest_root=data_root/L"alltest"/name;
 fs::create_directories(alltest_root);
 wchar_t exe[32768];GetModuleFileNameW(nullptr,exe,32768);std::wstring args=quoted(fs::path(exe))+L" --all-test "+quoted(alltest_root);
 STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
 if(CreateProcessW(exe,args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,appdir.c_str(),&si,&pi)){
  CloseHandle(pi.hThread);alltest_proc=pi.hProcess;alltest_summary=tr(L"Running isolated test…");note(tr(L"alltest"),tr(L"Started real gateway test"));
 }else alltest_summary=tr(L"Unable to start test");
}
void dash_rect(Graphics&g,RectF r,unsigned tint=0x1c2026){panel(g,r,20,c(tint,231),c(0x111316,236),c(0x73767e,112));}
void head(Graphics&g,const std::wstring&s,RectF r){txt(g,s,rect(r.X+16,r.Y+9,r.Width-32,25),11,c(0x999da7),true);}
void smalltog(Graphics&g,RectF r,bool on){panel(g,r,r.Height/2,c(on?0x88d2ae:0x3a3d45),c(on?0x75b99a:0x282b32),c(0x7b8788,90));disk(g,rect(on?r.GetRight()-r.Height+3:r.X+3,r.Y+3,r.Height-6,r.Height-6),c(0xf5f7fa));}
void render(Graphics&g){
 hot.clear();g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);g.Clear(c(0x090b0e));g.TranslateTransform(ui_x,ui_y);g.ScaleTransform(ui_scale,ui_scale);
 LinearGradientBrush bgbrush(rect(0,0,DW,DH),c(0x101217),c(0x070809),LinearGradientModeVertical);g.FillRectangle(&bgbrush,rect(0,0,DW,DH));
 glow(g,105,825,265,290,0x7961a8,48);glow(g,DW-175,670,295,380,0x39776c,37);glow(g,635,400,400,370,0x526683,22);
 const RioModel*m=rio_app_model();const auto&a=m->watch_services.agent;bool online=running&&m->online,pc=pending_review.is_object(),watch=m->approval_valid;
 Color main=c(0xe0e3eb),muted=c(0xa2a6af),dim=c(0x737982),mint=c(0xa5e4cb),blue=c(0xa9c7f5),amber=c(0xffd29b);
 const RioTask*t=nullptr;int queue=0;for(unsigned i=0;i<m->task_count;i++){auto&z=m->tasks[i];if(z.state==RIO_TASK_WAITING)++queue;if(z.id==m->selected_task)t=&z;}
 if(!t)for(unsigned i=0;i<m->task_count;i++){auto&z=m->tasks[i];if(!t||(z.state==RIO_TASK_RUNNING&&t->state!=RIO_TASK_RUNNING))t=&z;}
 // Side rail and custom title bar.
 dash_rect(g,rect(12,52,207,896),0x1b1d22);Bitmap iconBmp(48,48,48*4,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(desktop_seed));g.DrawImage(&iconBmp,rect(27,64,41,41));
 txt(g,L"RiOS Desktop",rect(72,63,143,30),17,main,true);txt(g,tr(L"Watch gateway"),rect(72,92,139,20),12,dim);
 const wchar_t* names[]={tr(L"Overview"),tr(L"Watch Lab"),tr(L"Agent"),tr(L"Tasks"),tr(L"Remote Bridge"),tr(L"Settings")};
 for(int i=0;i<6;i++){RectF r=rect(22,125+i*44,187,40);if(nav==i||hover_id==NAV0+i)panel(g,r,20,c(nav==i?0x34373d:0x26292e),c(0x24262b),c(0x969ba5,nav==i?115:35));icon(g,i,36,135+i*44,nav==i?blue:muted);txt(g,names[i],rect(65,125+i*44,139,40),15,nav==i?main:muted,nav==i);clickzone(r,NAV0+i);}
 if(visible(DC_PAIR)){
  RectF r=rect(26,545,179,232);dash_rect(g,r,0x25222c);head(g,tr(L"P A I R   A   W A T C H"),r);glow(g,115,655,86,85,0x8d7aae,32);
  disk(g,rect(83,589,60,60),c(0x292c36));icon(g,1,103,610,blue);txt(g,remote_active?tr(L"Gateway ready"):tr(L"Not paired"),rect(35,654,161,28),15,main,true,1);
  txt(g,remote_active?tr(L"Verified public TLS"):tr(L"No relay configured"),rect(35,683,161,24),12,muted,false,1);
  button(g,rect(39,724,153,35),remote_active?COPY:CFG,remote_active?tr(L"Pairing credentials"):tr(L"Relay settings"));
 }
 panel(g,rect(26,794,179,55),17,c(0x292b32),c(0x1b1c22),c(0x545762,120));icon(g,10,38,810,blue);txt(g,fs::path(workspace_path).filename()==L"Workspace"?tr(L"Workspace"):fs::path(workspace_path).filename().wstring(),rect(65,798,130,25),14,main,true);txt(g,tr(L"Local workspace  ⌄"),rect(65,824,130,16),11,dim);clickzone(rect(26,794,179,55),WORK_PICK,!running&&!starting);
 button(g,rect(26,861,179,36),CUSTOMIZE,tr(L"Customize cards"));button(g,rect(26,903,179,34),ALLTEST,alltest_proc?tr(L"ALLTEST running"):tr(L"ALLTEST"),!alltest_proc&&!alltest_mode,3);
 txt(g,L"RiOS",rect(25,6,165,29),13,dim);
 // Top command row, condensed like the latest concept.
 for(int i=0;i<3;++i){float x=DW-138+i*46;RectF rr=rect(x,0,42,42);if(hover_id==MINWINDOW+i)panel(g,rr,7,c(i==2?0x733b3f:0x2b2e34),c(0x22242a),c(0,0));if(i==0)line(g,x+17,22,x+26,22,muted);if(i==1){Pen p(muted,1);g.DrawRectangle(&p,rect(x+17,17,9,9));}if(i==2){line(g,x+17,17,x+27,27,muted);line(g,x+27,17,x+17,27,muted);}clickzone(rr,MINWINDOW+i);}
 float menuX=DW/2-200;button(g,rect(menuX,9,278,28),CUSTOMIZE,tr(L"Configure workspace   ·   Cards"));button(g,rect(menuX+289,9,86,28),LANGUAGE_TOGGLE,desktop_zh?L"EN / 中":L"中 / EN");
 bool right=visible(DC_GATEWAY)||visible(DC_DEVICES)||visible(DC_AGENT)||visible(DC_QUEUE)||visible(DC_APPROVAL)||pc||watch;
 float rightX=DW-369,centerRight=right?rightX-19:DW-20,centerWidth=centerRight-244;
 centerX=(244+centerRight)/2;watchX=int(centerX-233);watchY=143;
 txt(g,names[nav],rect(244,54,420,38),27,main,true);txt(g,synthetic?tr(L"Native simulator  ·  466 × 466  ·  Experiment"):running?tr(L"Native simulator  ·  466 × 466  ·  Live gateway"):starting?tr(L"Starting local gateway…"):tr(L"Native simulator  ·  466 × 466  ·  Offline"),rect(244,92,480,23),13,muted);
 float topRight=centerRight-7;
 panel(g,rect(topRight-264,62,190,35),17,c(0x23262c),c(0x17191d),c(0x51545c,110));panel(g,rect(topRight-(synthetic||starting?260:142),65,synthetic||starting?113:64,29),14,c(0x484553),c(0x292b32),c(0x777380,105));
 txt(g,tr(L"Experiment"),rect(topRight-262,62,117,35),13,synthetic?main:muted,true,1);txt(g,tr(L"Live"),rect(topRight-142,62,64,35),13,synthetic?muted:main,false,1);clickzone(rect(topRight-264,62,120,35),SW_EXP,!starting&&!stopping);clickzone(rect(topRight-144,62,70,35),SW_LIVE,!starting&&!stopping);
 button(g,rect(topRight-63,62,63,35),SCREENSHOT,tr(L"Capture"));
 // Real display chassis positioned by available space. No bitmap mask.
 auto saved=g.Save();g.TranslateTransform(float(watchX-417),float(watchY-244));frame(g);g.Restore(saved);
 // frame's hit zones use translated physical watch coordinates (correct after draw).
 for(auto&h:hot){if((h.id==CROWN&&h.rect.X==898)||(h.id==PLUS&&h.rect.X==891)){h.rect.X+=watchX-417;h.rect.Y+=watchY-244;}}
 // Tool rail: real mouse input modes, gesture hints below. Hold and drag through the same LVGL input queue.
 RectF rail=rect(259,231,64,302);dash_rect(g,rail,0x1c1e22);
 const wchar_t* gn[]={tr(L"Tap"),tr(L"Swipe"),tr(L"Hold"),tr(L"Voice")};
 for(int i=0;i<4;i++){float yy=247+i*70;RectF rr=rect(269,yy,44,44);panel(g,rr,22,c(gesture==i?0x34465c:0x24272c),c(0x1e2025),c(gesture==i?0x809bc3:0x565d66,145));icon(g,i==0?1:i==1?4:i==2?0:2,281,yy+12,gesture==i?blue:muted);txt(g,gn[i],rect(260,yy+44,62,20),11,muted,false,1);clickzone(rect(259,yy,64,62),GEST_TAP+i);}
 float dx=centerRight-100;
 txt(g,tr(L"S C A L E"),rect(dx,236,88,22),11,dim,true,2);txt(g,std::to_wstring(int(ui_scale*100))+L"%",rect(dx,257,88,24),16,main,true,2);
 txt(g,tr(L"F L U S H / S"),rect(dx,305,88,20),11,dim,true,2);txt(g,std::to_wstring(frame_fps),rect(dx,325,88,24),17,mint,true,2);
 txt(g,tr(L"T O U C H"),rect(dx,373,88,20),11,dim,true,2);txt(g,std::to_wstring(mx)+L", "+std::to_wstring(my),rect(dx-18,393,106,26),14,main,false,2,true);
 const wchar_t*hints[]={tr(L"Click the display"),tr(L"Drag to swipe"),tr(L"Press and hold"),tr(L"Hold Space · no microphone capture")};
 txt(g,hints[gesture],rect(337,642,centerRight-337,22),12,muted,false,1);
 // Experiment controls: actual synthetic sensor inputs and crown actions.
 if(visible(DC_TELEMETRY)){
  RectF r=rect(244,674,centerWidth,87);dash_rect(g,r,0x201e26);
  button(g,rect(256,697,33,33),MINUS,L"−");button(g,rect(296,690,54,47),CROWN,tr(L"Press"));button(g,rect(355,697,33,33),PLUS,L"+");
  txt(g,tr(L"Crown"),rect(254,676,137,17),11,muted,true,1);line(g,398,690,398,749,c(0x4a4f56));
  float cell=(centerWidth-165)/4;
  auto sensor=[&](int i,const wchar_t*label,const std::wstring&value,Color col){float x=408+i*cell;panel(g,rect(x,681,cell-8,72),14,c(0x26292d),c(0x181a1d),c(0x545862,88));txt(g,label,rect(x+8,685,cell-24,20),11,muted);txt(g,value,rect(x+9,705,cell-25,30),20,col,true);};
  sensor(0,tr(L"Battery"),synthetic?std::to_wstring(exp_battery)+L"%":L"—",mint);sensor(1,tr(L"Heart rate"),synthetic?std::to_wstring(exp_heart)+tr(L" bpm"):L"—",main);sensor(2,L"GPS",synthetic?(exp_gps?tr(L"Sim fix"):tr(L"Off")):L"—",amber);sensor(3,tr(L"Network"),online?tr(L"Online"):tr(L"Offline"),blue);
  if(synthetic){float x=408;button(g,rect(x+cell-63,731,25,19),BAT_DOWN,L"−");button(g,rect(x+cell-35,731,25,19),BAT_UP,L"+");x+=cell;button(g,rect(x+cell-63,731,25,19),HR_DOWN,L"−");button(g,rect(x+cell-35,731,25,19),HR_UP,L"+");clickzone(rect(408+2*cell,681,cell-8,72),GPS_TOGGLE);}
 }else{button(g,rect(centerX-112,685,65,32),MINUS,L"−");button(g,rect(centerX-36,681,75,40),CROWN,tr(L"Crown"));button(g,rect(centerX+48,685,65,32),PLUS,L"+");}
 // Bottom cards automatically proportionally reflow.
 std::vector<DashCard> lower;for(auto k:{DC_PROGRESS,DC_FILES,DC_LOG})if(visible(k))lower.push_back(k);
 float by=visible(DC_TELEMETRY)?773:739,bh=948-by;
 if(lower.empty()){txt(g,tr(L"Watch Lab · select cards in Customize"),rect(244,809,centerWidth,35),14,dim,false,1);}
 for(size_t i=0;i<lower.size();i++){
  float w=(centerWidth-8*(lower.size()-1))/lower.size();RectF r=rect(244+i*(w+8),by,w,bh);dash_rect(g,r,0x1d2026);auto k=lower[i];head(g,k==DC_PROGRESS?tr(L"T A S K   P R O G R E S S"):k==DC_FILES?tr(L"F I L E   P R E V I E W"):tr(L"O P E R A T I O N   L O G"),r);
  if(k==DC_PROGRESS){txt(g,t?wide(t->title):tr(L"No active task"),rect(r.X+16,by+39,w-32,30),17,main,true);if(t){progress(g,r.X+16,by+79,w-32,t->progress,task_color(*t));txt(g,t->progress>=0?std::to_wstring(t->progress)+L"%  ·  "+task_state(*t):task_state(*t),rect(r.X+16,by+87,w-32,25),13,task_color(*t));txt(g,wide(t->subtitle),rect(r.X+16,by+113,w-32,23),12,muted);}else txt(g,tr(L"Real gateway task state"),rect(r.X+16,by+83,w-32,25),12,muted);button(g,rect(r.X+16,r.GetBottom()-39,w-32,28),NAV3,tr(L"Open tasks"));}
  if(k==DC_FILES){unsigned count=t?t->files+t->shots:0;txt(g,t?std::to_wstring(count)+tr(L" attachments"):tr(L"No result files"),rect(r.X+16,by+39,w-32,26),16,main,true);RioAttachment at[4]{};unsigned n=t?rio_app_copy_task_attachments(t->id,at,4):0;for(unsigned j=0;j<std::min(n,2u);j++)txt(g,wide(at[j].name),rect(r.X+16,by+75+j*22,w-32,22),12,blue,false,0,true);if(!n)txt(g,count?tr(L"Open to fetch actual result"):tr(L"Verified files appear here"),rect(r.X+16,by+75,w-32,26),12,muted);button(g,rect(r.X+16,r.GetBottom()-39,w-32,28),OPEN_RESULT_FILES,tr(L"Open native preview"),count>0);}
  if(k==DC_LOG){int len=std::min<int>(5,history.size());for(int j=0;j<len;j++){const auto&z=history[history.size()-len+j];txt(g,z.stamp+L"  "+z.kind,rect(r.X+12,by+35+j*25,w-24,14),10,blue,false,0,true);txt(g,z.desc,rect(r.X+12,by+49+j*25,w-24,12),10,muted);}if(!len)txt(g,tr(L"No session events yet"),rect(r.X+16,by+65,w-32,25),12,dim);}
 }
 // Independent right-side cards, auto-flow by count, approval forced visible when pending.
 std::vector<std::pair<DashCard,int>> rightCards;for(auto k:{DC_GATEWAY,DC_DEVICES,DC_AGENT,DC_QUEUE,DC_APPROVAL})if(visible(k)||(k==DC_APPROVAL&&(pc||watch)))rightCards.push_back({k,k==DC_GATEWAY?225:k==DC_DEVICES?160:k==DC_AGENT?120:k==DC_QUEUE?150:205});
 float total=0;for(auto z:rightCards)total+=z.second;float avail=896-9*std::max<int>(0,int(rightCards.size())-1);float y=52,rw=357;
 for(auto [k,baseh]:rightCards){
  float h=std::min(baseh*1.23f,baseh*avail/std::max(1.f,total));RectF r=rect(rightX,y,rw,h);dash_rect(g,r,k==DC_GATEWAY?0x20242d:k==DC_AGENT||k==DC_QUEUE?0x182526:k==DC_APPROVAL&&(pc||watch)?0x2b251e:0x1b1e23);float x=r.X+15,w=r.Width-30;
  if(k==DC_GATEWAY){
   head(g,tr(L"G A T E W A Y"),r);txt(g,online?tr(L"● Connected"):tr(L"● Offline"),rect(x+192,y+9,w-192,25),12,online?mint:amber,false,2);
   txt(g,a.latency_valid&&online?std::to_wstring(a.gateway_latency_ms):L"—",rect(x,y+33,100,44),34,main);txt(g,L"ms",rect(x+90,y+53,28,23),12,muted);
   if(a.latency_valid&&online&&(latency_history.empty()||latency_history.back()!=a.gateway_latency_ms)){latency_history.push_back(a.gateway_latency_ms);if(latency_history.size()>16)latency_history.erase(latency_history.begin());}
   if(latency_history.size()>1){unsigned hi=*std::max_element(latency_history.begin(),latency_history.end()),lo=*std::min_element(latency_history.begin(),latency_history.end());float lx=0,ly=0;for(size_t j=0;j<latency_history.size();j++){float xx=x+130+190.f*j/(latency_history.size()-1),yy=y+83-38.f*(latency_history[j]-lo)/std::max(1u,hi-lo);if(j)line(g,lx,ly,xx,yy,blue,1.8);lx=xx;ly=yy;}disk(g,rect(lx-2,ly-2,4,4),blue);}
   panel(g,rect(x,y+89,w,33),13,c(0x14171c),c(0x101214),c(0x3b3e46,80));txt(g,remote_active?wide(origin):running?get(gateway_label):tr(L"Local gateway offline"),rect(x+10,y+89,w-20,33),12,muted,false,0,true);
   txt(g,remote_active?tr(L"TLS verified · authenticated"):tr(L"SSH relay not connected"),rect(x,y+126,w,22),12,remote_active?mint:dim);
   button(g,rect(x,y+h-43,(w-8)/2,32),remote_active?ENDREMOTE:REMOTE,remote_active?tr(L"Disconnect"):tr(L"Connect"),running&&!remote_busy&&!stopping);button(g,rect(x+(w+8)/2,y+h-43,(w-8)/2,32),remote_active?COPY:CFG,remote_active?tr(L"Credentials"):tr(L"Relay settings"));
  }
  if(k==DC_DEVICES){head(g,tr(L"D E V I C E S"),r);const wchar_t* dev[]={L"RiOS Watch S1",tr(L"Native simulator"),tr(L"Phone bridge")};std::wstring vals[]={tr(L"Not linked"),online?tr(L"Online"):tr(L"Offline"),m->watch_services.phone.connected?tr(L"Online"):tr(L"Not linked")};for(int j=0;j<3;j++){float yy=y+35+j*34;icon(g,j==0?1:j==1?0:10,x,yy+4,muted);txt(g,dev[j],rect(x+30,yy,w-142,28),14,main);txt(g,vals[j],rect(x+w-113,yy,113,28),12,vals[j]==tr(L"Online")?mint:dim,false,2);}}
  if(k==DC_AGENT){head(g,tr(L"A G E N T"),r);txt(g,a.model[0]?wide(a.model):synthetic?tr(L"Pi fixture"):tr(L"Model offline"),rect(x+166,y+9,w-166,25),12,muted,false,2);txt(g,L"Pi Durable Agent",rect(x,y+34,w-110,28),16,main,true);txt(g,t?task_state(*t):online?tr(L"Ready"):tr(L"Offline"),rect(x+w-110,y+34,110,28),12,blue,false,2);progress(g,x,y+69,w,t?t->progress:-1,mint);txt(g,a.available?std::to_wstring(a.reported_tokens)+tr(L" reported tokens"):tr(L"Gateway-reported model status"),rect(x,y+80,w,24),11,muted);}
  if(k==DC_QUEUE){head(g,tr(L"T A S K   Q U E U E"),r);txt(g,std::to_wstring(m->task_count)+L" · "+std::to_wstring(queue)+tr(L" queued"),rect(x+172,y+9,w-172,25),11,muted,false,2);if(!m->task_count)txt(g,tr(L"No tasks yet"),rect(x,y+45,w,35),14,dim);for(unsigned j=0;j<std::min<unsigned>(m->task_count,3);j++){auto&z=m->tasks[j];float yy=y+35+j*34;ring(g,rect(x,yy+5,19,19),task_color(z),2.2);txt(g,wide(z.title),rect(x+29,yy,w-111,27),14,main);txt(g,z.progress>=0?std::to_wstring(z.progress)+L"%":task_state(z),rect(x+w-83,yy,83,27),12,task_color(z),false,2);clickzone(rect(x,yy,w,31),300+j);}}
  if(k==DC_APPROVAL){head(g,pc?tr(L"P C   A P P R O V A L"):watch?tr(L"W A T C H   A P P R O V A L"):tr(L"A P P R O V A L S"),r);if(pc||watch){txt(g,pc?tr(L"Independent PC operation"):wide(m->approval.action),rect(x,y+34,w-45,27),16,main,true);if(watch&&!pc)txt(g,std::to_wstring((m->approval.expires_in_ms+999)/1000)+tr(L"s"),rect(x+w-45,y+35,45,25),14,amber,false,2);txt(g,pc?tr(L"Exact scope requires separate consent"):wide(m->approval.scope),rect(x,y+68,w,25),12,muted,false,0,true);button(g,rect(x,y+h-44,pc?(w-8)/2:w,34),pc?REVIEW:OPEN_WATCH_REVIEW,pc?tr(L"Review & approve"):tr(L"Review on watch"),true,1);if(pc)button(g,rect(x+(w+8)/2,y+h-44,(w-8)/2,34),REJECT,tr(L"Reject"),true,2);}
   else{disk(g,rect(x,y+40,32,32),c(0x28443b));line(g,x+8,y+56,x+14,y+62,mint,2);line(g,x+14,y+62,x+24,y+50,mint,2);txt(g,tr(L"No pending approvals"),rect(x+42,y+40,w-42,32),15,main,true);txt(g,tr(L"Watch and PC consent remain separate."),rect(x,y+82,w,22),12,muted);button(g,rect(x,y+h-42,w,31),STOP_GATEWAY,tr(L"Stop gateway"),running&&!stopping);}}
  y+=h+9;
 }
 // Settings / agent controls retain access even when their card is hidden.
 if(nav==2||nav==4||nav==5){RectF rr=rect(248,129,143,94);dash_rect(g,rr,0x21252a);button(g,rect(258,137,123,32),nav==2?OPEN_CHAT:nav==4?CFG:CUSTOMIZE,nav==2?tr(L"Chat"):nav==4?tr(L"Relay config"):tr(L"Cards"));button(g,rect(258,175,123,32),nav==2?OPEN_WATCH_SETTINGS:nav==4?COPY:STOP_GATEWAY,nav==2?tr(L"Agent settings"):nav==4?tr(L"Credentials"):tr(L"Stop gateway"),nav==4?remote_active:nav==5?running:true);}
 if(!backend_error.empty())txt(g,backend_error,rect(244,117,centerWidth-20,22),11,c(0xffa59c));
 // test result is always reachable, even after hiding log or progress cards.
 if(alltest_proc||!alltest_root.empty()){float x=centerRight-178;button(g,rect(x,119,175,28),OPEN_REPORT,alltest_summary,!alltest_proc&&fs::exists(alltest_root/L"alltest.json"));}
 if(customize){
  SolidBrush shade(c(0x05070a,205));g.FillRectangle(&shade,rect(0,0,DW,DH));hot.clear();
  float modalX=(DW-1440)/2;RectF rr=rect(modalX+465,143,510,675);dash_rect(g,rr,0x252934);txt(g,tr(L"Customize Watch Lab"),rect(modalX+491,166,440,42),25,main,true);txt(g,tr(L"Choose visible cards · layout adapts automatically"),rect(modalX+491,209,440,25),13,muted);
  for(int j=0;j<DC_COUNT;j++){float yy=246+j*46;RectF r=rect(modalX+490,yy,460,39);panel(g,r,13,c(0x30333b),c(0x202329),c(0x545963,100));txt(g,tr(card_names[j]),rect(modalX+505,yy,320,39),15,main);smalltog(g,rect(modalX+893,yy+9,41,21),visible(DashCard(j)));clickzone(r,TOGGLE_BASE+j);}
  txt(g,tr(L"Pending approvals stay visible for safety."),rect(modalX+491,713,458,26),12,muted);
  button(g,rect(modalX+490,759,211,38),RESET_CARDS,tr(L"Reset layout"));button(g,rect(modalX+711,759,239,38),CLOSE_CUSTOM,tr(L"Done"),true,3);
 }
}
