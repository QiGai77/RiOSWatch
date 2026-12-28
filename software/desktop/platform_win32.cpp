// Windows control surface + the exact 466 x 466 LVGL core. No second UI renderer.
#include "rio_host.h"
#include "rio_app.h"
#include "rio_svg_host_assets.h"
#include "rio_gateway_host.h"
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <gdiplus.h>
#include <cmath>
#include "desktop_seed.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <array>
using json=nlohmann::json;
namespace fs=std::filesystem;
namespace {
constexpr int WATCH=466;
constexpr COLORREF BG=RGB(12,14,19), FG=RGB(229,233,243), MUTED=RGB(145,155,176), ACCENT=RGB(171,200,247), CARD=RGB(24,28,36);
constexpr UINT RESPONSE=WM_APP+1;
std::wstring backend_error;
enum { EXP=101,LIVE,STOP,CFG,REMOTE,ENDREMOTE,COPY,REVIEW,REJECT,WORK,CROWN,PLUS,MINUS };
HWND hwnd=nullptr, workspace_box=nullptr, gateway_label=nullptr, remote_label=nullptr, review_box=nullptr, mode_label=nullptr;
HWND exp_btn=nullptr, live_btn=nullptr, stop_btn=nullptr, rem_btn=nullptr, end_btn=nullptr, copy_btn=nullptr, review_btn=nullptr,reject_btn=nullptr;
HFONT font=nullptr, font_small=nullptr, font_title=nullptr; HBRUSH bg=nullptr, card=nullptr; bool synthetic=false;bool alive=true,down=false,ptt=false,starting=false,stopping=false,running=false,remote_busy=false,remote_active=false,status_pending=false;int mx=233,my=233;uint32_t last_gps_generation=0;int gps_index=0;uint64_t last_sensor=0;
std::unique_ptr<RioGatewayHost> gateway;rio_host_assets::Pack pack;
std::vector<uint32_t> pixels(WATCH*WATCH);uint64_t last_frame=0;
fs::path appdir, data_root, smoke_dir;std::string token, origin;std::wstring ca_path, config_path; json pending_review;
HANDLE child=nullptr, job=nullptr, to_child=nullptr, from_child=nullptr;std::thread reader;
std::chrono::steady_clock::time_point last_poll, last_tick, smoke_start;int smoke_step=0, exit_code=0;
std::wstring wide(const std::string&s){if(s.empty())return{};int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),nullptr,0);if(n<=0)return L"[invalid text]";std::wstring w(n,L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),w.data(),n);return w;}
std::string utf8(const std::wstring&w){if(w.empty())return{};int n=WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),nullptr,0,nullptr,nullptr);std::string s(n,'\0');if(n)WideCharToMultiByte(CP_UTF8,0,w.data(),(int)w.size(),s.data(),n,nullptr,nullptr);return s;}
std::wstring get(HWND h){int n=GetWindowTextLengthW(h);std::wstring w(n+1,L'\0');GetWindowTextW(h,w.data(),n+1);w.resize(n);return w;}
void set(HWND h,const std::wstring&s){SetWindowTextW(h,s.c_str());}
void set_enabled(){if(hwnd)InvalidateRect(hwnd,nullptr,FALSE);}
std::string random_token(){unsigned char b[32];if(BCryptGenRandom(nullptr,b,sizeof b,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)throw std::runtime_error("secure random unavailable");const char*h="0123456789abcdef";std::string t;for(auto v:b){t+=h[v>>4];t+=h[v&15];}return t;}
std::wstring quoted(const fs::path&p){return L"\""+p.wstring()+L"\"";}
bool write_line(const json&j){if(!to_child)return false;std::string line=j.dump()+"\n";size_t off=0;while(off<line.size()){DWORD n=0;if(!WriteFile(to_child,line.data()+off,DWORD(line.size()-off),&n,nullptr)||!n)return false;off+=n;}return true;}
void close_handle(HANDLE&h){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=nullptr;}
bool launch_backend(){
 auto py=appdir/L"python"/L"python.exe";auto script=appdir/L"software"/L"desktop"/L"bridge_backend.py";
 if(!fs::is_regular_file(py)||!fs::is_regular_file(script))return false;
 SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE input_read=nullptr,output_write=nullptr;
 if(!CreatePipe(&input_read,&to_child,&sa,0)||!CreatePipe(&from_child,&output_write,&sa,0))return false;
 SetHandleInformation(to_child,HANDLE_FLAG_INHERIT,0);SetHandleInformation(from_child,HANDLE_FLAG_INHERIT,0);
 HANDLE null=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
 STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES;si.hStdInput=input_read;si.hStdOutput=output_write;si.hStdError=null;
 PROCESS_INFORMATION pi{};std::wstring command=quoted(py)+L" -u "+quoted(script)+L" --data-root "+quoted(data_root);
 BOOL ok=CreateProcessW(py.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,appdir.c_str(),&si,&pi);
 close_handle(input_read);close_handle(output_write);close_handle(null);
 if(!ok){close_handle(to_child);close_handle(from_child);return false;}
 child=pi.hProcess;CloseHandle(pi.hThread);
 job=CreateJobObjectW(nullptr,nullptr);if(job){JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};lim.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;SetInformationJobObject(job,JobObjectExtendedLimitInformation,&lim,sizeof lim);if(!AssignProcessToJobObject(job,child))close_handle(job);}
 reader=std::thread([]{
    std::string rest;char buf[4096];DWORD count=0;
    while(ReadFile(from_child,buf,sizeof buf,&count,nullptr)&&count){rest.append(buf,count);if(rest.size()>256*1024)break;size_t k;while((k=rest.find('\n'))!=std::string::npos){std::string line=rest.substr(0,k);rest.erase(0,k+1);auto p=new std::string(std::move(line));if(!PostMessageW(hwnd,RESPONSE,0,reinterpret_cast<LPARAM>(p)))delete p;}}
    auto p=new std::string("{\"ok\":false,\"op\":\"process\",\"error\":\"Backend exited\"}");
    if(!PostMessageW(hwnd,RESPONSE,0,reinterpret_cast<LPARAM>(p)))delete p;
 });
 return true;
}
void release_pointer(){if(down){down=false;rio_host::set_pointer(mx,my,false);}if(ptt){ptt=false;rio_app_input_talk(false);}}
void shutdown_backend(){
 release_pointer();gateway.reset();if(to_child){write_line({{"op","exit"}});close_handle(to_child);}
 if(child&&WaitForSingleObject(child,3000)==WAIT_TIMEOUT){if(job)TerminateJobObject(job,1);else TerminateProcess(child,1);WaitForSingleObject(child,1000);}
 close_handle(job);close_handle(child);if(reader.joinable())reader.join();close_handle(from_child);
}
void update_gateway(const json&r){
 if(!r.value("running",false)){synthetic=false;rio_app_set_local_sensors(nullptr);rio_app_set_gps_sources(0);running=false;stopping=false;starting=false;gateway.reset();remote_active=false;pending_review=nullptr;set(gateway_label,L"Gateway stopped");set(mode_label,L"Choose Experiment or Live");set(remote_label,L"Remote off");set(review_box,L"No PC action pending.");set_enabled();return;}
 running=true;starting=false;stopping=false;
 if(!gateway){try{gateway=std::make_unique<RioGatewayHost>("http://127.0.0.1:"+std::to_string(r.at("port").get<unsigned>()),token);}catch(...){set(gateway_label,L"Gateway connection failed");}}
 auto mode=r.value("mode",std::string{});synthetic=mode=="experiment";rio_app_set_gps_sources(synthetic?RIO_GPS_LOCAL:0);set(mode_label,synthetic?L"EXPERIMENT  ·  synthetic model and sensors":L"LIVE  ·  owner-approved PC workspace");
 set(gateway_label,L"Gateway 127.0.0.1:"+std::to_wstring(r.value("port",0))+L"  |  "+std::to_wstring(r.value("task_count",0))+L" tasks");
 config_path=wide(r.value("config",std::string{}));origin=r.value("origin",std::string{});ca_path=wide(r.value("ca",std::string{}));remote_active=r.value("remote",false);
 set(remote_label,remote_active?L"Verified · "+wide(origin):L"Remote off · SSH + end-to-end HTTPS");
 pending_review=r.value("pc_review",json(nullptr));
 if(pending_review.is_object())set(review_box,wide(pending_review.dump(2)));
 else set(review_box,mode=="live"&&!r.value("pc_connected",true)?L"PC pairing expired. Restart Live to pair again.":L"No PC action pending. Device-side approvals stay separate.");
 set_enabled();
}
void response(std::string line){
 try{
  json j=json::parse(line);std::string op=j.value("op",std::string{});if(op=="status")status_pending=false;
  if(op=="start_remote"||op=="stop_remote")remote_busy=false;
  if(!j.value("ok",false)){
   if(op=="start")starting=false;if(op=="stop")stopping=false;
   if(op=="process"){running=false;starting=false;stopping=false;gateway.reset();}
   auto err=wide(j.value("error",std::string("Backend error")));set(remote_label,err);backend_error=err;
   if(!smoke_dir.empty()){exit_code=1;alive=false;}
   set_enabled();return;
  }
  if(op!="status")backend_error.clear();
  if(j.contains("result")&&j["result"].is_object()&&j["result"].contains("running"))update_gateway(j["result"]);
 }catch(...){set(remote_label,L"Invalid backend response");}
}
void begin(bool live){
 if(running||starting||stopping)return;
 if(live&&MessageBoxW(hwnd,L"Use the selected PC workspace in Live mode? Each PC operation requires separate owner review. No background command runs automatically.",L"RiOS Live",MB_OKCANCEL|MB_ICONWARNING)!=IDOK)return;
 try{token=random_token();starting=true;set(gateway_label,L"Starting local gateway...");set_enabled();
 if(!write_line({{"op","start"},{"mode",live?"live":"experiment"},{"workspace",utf8(get(workspace_box))},{"token",token}}))throw std::runtime_error("backend disconnected");}
 catch(...){starting=false;set(gateway_label,L"Unable to start gateway");backend_error=L"Unable to start gateway";set_enabled();}
}
void command(int id){
 switch(id){
 case EXP:begin(false);break;case LIVE:begin(true);break;
 case STOP:if(running&&!stopping){stopping=true;gateway.reset();set_enabled();write_line({{"op","stop"}});}break;
 case CFG:if(!config_path.empty())ShellExecuteW(hwnd,L"open",L"notepad.exe", (L"\""+config_path+L"\"").c_str(),nullptr,SW_SHOWNORMAL);break;
 case REMOTE:
  if(running&&!remote_busy&&MessageBoxW(hwnd,L"Connect to your configured SSH relay? Only the TLS gateway port is forwarded. You must own and trust the relay and its SSH host key.",L"Enable remote connection",MB_OKCANCEL|MB_ICONWARNING)==IDOK){
   remote_busy=true;set(remote_label,L"Connecting and verifying public HTTPS...");set_enabled();write_line({{"op","start_remote"}});}
  break;
 case ENDREMOTE:if(remote_active&&!remote_busy){remote_busy=true;set_enabled();write_line({{"op","stop_remote"}});}break;
 case COPY:{
   if(!remote_active)break;
   std::wstring data=L"HTTPS origin: "+wide(origin)+L"\r\nBearer token: "+wide(token)+L"\r\nWatch CA (PEM file): "+ca_path;
   if(OpenClipboard(hwnd)){EmptyClipboard();auto mem=GlobalAlloc(GMEM_MOVEABLE,(data.size()+1)*sizeof(wchar_t));if(mem){auto ptr=GlobalLock(mem);if(ptr){memcpy(ptr,data.c_str(),(data.size()+1)*sizeof(wchar_t));GlobalUnlock(mem);if(!SetClipboardData(CF_UNICODETEXT,mem))GlobalFree(mem);}else GlobalFree(mem);}CloseClipboard();}
   MessageBoxW(hwnd,L"Pairing data copied to clipboard. Keep the bearer token private; restarting the gateway rotates it.",L"RiOS pairing",MB_OK);break;}
 case REVIEW:case REJECT:if(pending_review.is_object()){
   auto exact=wide(pending_review.dump(2));if(id==REJECT||MessageBoxW(hwnd,exact.c_str(),L"Approve this exact PC action?",MB_YESNO|MB_ICONWARNING)==IDYES){
     write_line({{"op","pc_decide"},{"id",pending_review.at("id")},{"digest",pending_review.at("digest")},{"allow",id==REVIEW}});pending_review=nullptr;set_enabled();}
  }break;
 case CROWN:rio_app_input_crown_click();break;
 case PLUS:rio_app_input_plus();break;
 case MINUS:rio_app_input_minus();break;
 }
}
void init_controls(){
 auto hidden=[&](const wchar_t*text){return CreateWindowExW(0,L"EDIT",text,WS_CHILD,0,0,1,1,hwnd,nullptr,GetModuleHandleW(nullptr),nullptr);};
 workspace_box=hidden((data_root/L"Workspace").c_str());gateway_label=hidden(L"Gateway stopped");remote_label=hidden(L"Remote off");review_box=hidden(L"");mode_label=hidden(L"");
}
// Native Win32/GDI+ design system in a fixed 1440x960 reference coordinate space.
// Only the outer shell is drawn here; all watch pixels and touch actions are LVGL.
using namespace Gdiplus;
constexpr float DW=1440,DH=960;
constexpr int WATCH_X=417,WATCH_Y=244;
enum {NAV0=200,NAV1,NAV2,NAV3,NAV4,NAV5,SW_LIVE,SW_EXP,OPEN_WATCH_REVIEW,OPEN_CHAT,OPEN_APPS,OPEN_WATCH_SETTINGS,MINWINDOW,MAXWINDOW,CLOSEWINDOW,WORK_PICK,SHOW_REVIEW,OPEN_WATCH_HOME,STOP_GATEWAY};
int nav=1,hover_id=0; bool requested_mode=false,mode_change=false;
float ui_scale=1,ui_x=0,ui_y=0;
struct Hot { RectF rect;int id;bool enabled;};
std::vector<Hot> hot;
ULONG_PTR gdip_token=0;PrivateFontCollection private_fonts;std::unique_ptr<FontFamily> family;
std::wstring workspace_path; std::vector<unsigned> latency_history;
Color c(unsigned rgb,int a=255){return Color(BYTE(a),BYTE(rgb>>16),BYTE(rgb>>8),BYTE(rgb));}
RectF rect(float x,float y,float w,float h){return RectF(x,y,w,h);}
void rounded(GraphicsPath& p,RectF r,float radius){
 float d=std::min(std::min(r.Width,r.Height),radius*2);
 if(d<=1){p.AddRectangle(r);return;}
 p.AddArc(r.X,r.Y,d,d,180,90);p.AddArc(r.GetRight()-d,r.Y,d,d,270,90);p.AddArc(r.GetRight()-d,r.GetBottom()-d,d,d,0,90);p.AddArc(r.X,r.GetBottom()-d,d,d,90,90);p.CloseFigure();
}
void panel(Graphics&g,RectF r,float rad,Color top,Color bottom,Color edge,float ew=1){
 GraphicsPath p;rounded(p,r,rad);LinearGradientBrush brush(r,top,bottom,LinearGradientModeVertical);g.FillPath(&brush,&p);Pen pen(edge,ew);g.DrawPath(&pen,&p);
}
void line(Graphics&g,float x,float y,float x2,float y2,Color color,float w=1){
 Pen pen(color,w);pen.SetStartCap(LineCapRound);pen.SetEndCap(LineCapRound);g.DrawLine(&pen,x,y,x2,y2);
}
void disk(Graphics&g,RectF r,Color color){SolidBrush b(color);g.FillEllipse(&b,r);}
void ring(Graphics&g,RectF r,Color color,float width){Pen p(color,width);g.DrawEllipse(&p,r);}
void glow(Graphics&g,float x,float y,float rx,float ry,unsigned rgb, int opacity){
 GraphicsPath path;path.AddEllipse(rect(x-rx,y-ry,rx*2,ry*2));PathGradientBrush b(&path);b.SetCenterPoint(PointF(x,y));b.SetCenterColor(c(rgb,opacity));Color edge=c(rgb,0);INT count=1;b.SetSurroundColors(&edge,&count);g.FillPath(&b,&path);
}
void txt(Graphics&g,const std::wstring&s,RectF r,float size,Color color,bool bold=false,int align=0,bool mono=false){
 FontFamily fallback(mono?L"Consolas":L"Segoe UI");FontFamily* ff=(!mono&&family&&family->GetLastStatus()==Ok)?family.get():&fallback;
 Font f(ff,size,bold?FontStyleBold:FontStyleRegular,UnitPixel);if(f.GetLastStatus()!=Ok){Font alt(&fallback,size,bold?FontStyleBold:FontStyleRegular,UnitPixel);SolidBrush br(color);StringFormat sf;sf.SetAlignment(align==1?StringAlignmentCenter:align==2?StringAlignmentFar:StringAlignmentNear);sf.SetLineAlignment(StringAlignmentCenter);sf.SetTrimming(StringTrimmingEllipsisCharacter);sf.SetFormatFlags(StringFormatFlagsNoWrap);g.DrawString(s.c_str(),int(s.size()),&alt,r,&sf,&br);return;}
 SolidBrush br(color);StringFormat sf;sf.SetAlignment(align==1?StringAlignmentCenter:align==2?StringAlignmentFar:StringAlignmentNear);sf.SetLineAlignment(StringAlignmentCenter);sf.SetTrimming(StringTrimmingEllipsisCharacter);sf.SetFormatFlags(StringFormatFlagsNoWrap);g.DrawString(s.c_str(),int(s.size()),&f,r,&sf,&br);
}
void icon(Graphics&g,int kind,float x,float y,Color co){
 Pen p(co,1.5f);p.SetStartCap(LineCapRound);p.SetEndCap(LineCapRound);p.SetLineJoin(LineJoinRound);
 auto L=[&](float a,float b,float d,float e){g.DrawLine(&p,x+a,y+b,x+d,y+e);};
 auto R=[&](float a,float b,float w,float h){GraphicsPath q;rounded(q,rect(x+a,y+b,w,h),1.5);g.DrawPath(&p,&q);};
 auto E=[&](float a,float b,float w,float h){g.DrawEllipse(&p,rect(x+a,y+b,w,h));};
 switch(kind){
 case 0:for(int a=0;a<2;++a)for(int b=0;b<2;++b)R(2+a*9,2+b*9,6,6);break;
 case 1:R(5,4,10,13);L(8,1,12,1);L(8,20,12,20);L(10,7,10,11);L(10,11,13,11);break;
 case 2:R(2,6,16,11);L(10,6,10,2);E(6,10,1,1);E(13,10,1,1);L(7,14,13,14);break;
 case 3:for(int j=0;j<3;++j){L(2,4+j*6,4,6+j*6);L(4,6+j*6,6,3+j*6);L(9,5+j*6,19,5+j*6);}break;
 case 4:E(2,2,16,16);E(6,2,8,16);L(2,10,18,10);break;
 case 5:E(5,5,10,10);E(8,8,4,4);for(int j=0;j<8;++j){float a=j*3.14159f/4;L(10+7*cosf(a),10+7*sinf(a),10+9*cosf(a),10+9*sinf(a));}break;
 case 6:R(2,5,15,10);L(18,8,18,12);break;
 case 7:{PointF q[]={{x+10,y+17},{x+2,y+9},{x+2,y+5},{x+6,y+3},{x+10,y+7},{x+14,y+3},{x+18,y+5},{x+18,y+9},{x+10,y+17}};g.DrawLines(&p,q,9);break;}
 case 8:E(4,2,12,12);L(4,9,10,19);L(16,9,10,19);E(8,6,4,4);break;
 case 9:for(int j=0;j<3;++j)g.DrawArc(&p,rect(x+2+j*3,y+3+j*3,16-j*6,16-j*6),220,100);break;
 case 10:R(2,6,16,12);L(2,6,2,3);L(2,3,8,3);L(8,3,10,6);break;
 }
}
void clickzone(RectF r,int id,bool enabled=true){hot.push_back({r,id,enabled});}
void button(Graphics&g,RectF r,int id,const std::wstring&s,bool enabled=true,int style=0){
 const bool h=enabled&&hover_id==id; Color top=c(style==1?0xffd49e:style==2?0x4b2627:style==3?0xa9c5f5:0x25282c),bot=c(style==1?0xf8bd82:style==2?0x392023:style==3?0x93b3ea:0x1c1e22);
 if(h&&style==0)top=c(0x373d45);
 if(!enabled){top=c(0x1b1d20);bot=c(0x18191c);}
 panel(g,r,r.Height/2,top,bot,c(style==1?0xffdbac:style==2?0x754143:style==3?0xbcd8ff:0x45474d,enabled?170:65));
 txt(g,s,r,14,enabled?c(style==1?0x352417:style==2?0xf1a29c:style==3?0x15243e:0xcbd0d9):c(0x62666c),true,1);clickzone(r,id,enabled);
}
void frame(Graphics&g){
 auto f=rio_host::flush_count();if(f!=last_frame){auto b=rio_host::framebuffer();for(size_t i=0;i<pixels.size();++i){uint16_t p=b[i];uint32_t r=(p>>11)&31,gg=(p>>5)&63,bl=p&31;pixels[i]=0xff000000|((r<<3|r>>2)<<16)|((gg<<2|gg>>4)<<8)|(bl<<3|bl>>2);}last_frame=f;}
 // Handset chassis uses real geometry, not a screenshot; display is native RGB565.
 glow(g,650,475,340,340,0x7c9fbf,27);glow(g,650,720,340,100,0x7396ba,10);
 RectF outer=rect(391,218,518,518);LinearGradientBrush metal(outer,c(0x555860),c(0x111317),LinearGradientModeForwardDiagonal);
 g.FillEllipse(&metal,outer);ring(g,outer,c(0xbfc4cb,64),2);disk(g,rect(400,227,500,500),c(0x030405));ring(g,rect(412,239,476,476),c(0x292e37),2.5);
 panel(g,rect(902,414,27,66),8,c(0x50545c),c(0x22252a),c(0x858a91,130));
 for(int j=0;j<14;j++)line(g,904,419+j*4,926,419+j*4,c(0x9ba2ab,105));
 panel(g,rect(895,509,17,47),7,c(0x464b52),c(0x25282e),c(0x777b82,110));
 clickzone(rect(898,408,36,76),CROWN);clickzone(rect(891,504,28,56),PLUS);
 Bitmap b(WATCH,WATCH,WATCH*4,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(pixels.data()));
 GraphicsPath cp;cp.AddEllipse(rect(WATCH_X,WATCH_Y,WATCH,WATCH));auto st=g.Save();g.SetClip(&cp);g.SetInterpolationMode(InterpolationModeHighQualityBicubic);g.DrawImage(&b,rect(WATCH_X,WATCH_Y,WATCH,WATCH));g.Restore(st);
}
std::wstring task_state(const RioTask&t){switch(t.state){case RIO_TASK_RUNNING:return L"Running";case RIO_TASK_WAITING:return L"Queued";case RIO_TASK_PAUSED:return L"Paused";case RIO_TASK_DONE:return L"Ready";case RIO_TASK_FAILED:return L"Failed";default:return L"Cancelled";}}
Color task_color(const RioTask&t){return c(t.state==RIO_TASK_DONE?0x9ee4c1:t.state==RIO_TASK_FAILED?0xf39189:t.state==RIO_TASK_RUNNING?0xa8c7f7:0x9c9ea8);}
void progress(Graphics&g,float x,float y,float w,int value,Color accent){
 for(int j=0;j<7;++j){float ww=(w-24)/7;float px=x+j*(ww+4);panel(g,rect(px,y,ww,5),2.5,c(0x303239),c(0x282a30),c(0x303239,0));
 if(value>=0){float f=std::clamp((value/100.f*7-j),0.f,1.f);if(f>0)panel(g,rect(px,y,ww*f,5),2.5,accent,accent,c(0,0));}}
}
void render(Graphics&g){
 hot.clear();g.SetSmoothingMode(SmoothingModeAntiAlias);g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);g.Clear(c(0x0b0d10));
 g.TranslateTransform(ui_x,ui_y);g.ScaleTransform(ui_scale,ui_scale);
 LinearGradientBrush bgbrush(rect(0,0,DW,DH),c(0x101217),c(0x08090a),LinearGradientModeVertical);g.FillRectangle(&bgbrush,rect(0,0,DW,DH));
 glow(g,107,790,230,260,0x7961a8,38);glow(g,1280,663,280,350,0x39776c,36);glow(g,675,287,464,270,0x526683,18);
 const RioModel*m=rio_app_model();const auto&agent=m->watch_services.agent;bool online=running&&m->online;Color main=c(0xe1e3e9), muted=c(0x969ba6),faint=c(0x676d77),mint=c(0xa5e4cb),blue=c(0xa9c7f5);
 // Navigation glass column.
 panel(g,rect(12,12,200,936),26,c(0x1c1e23,218),c(0x111217,200),c(0x72757e,115));
 // Actual RIO icon from original seed asset downsampled into the native executable.
 Bitmap iconBmp(48,48,48*4,PixelFormat32bppARGB,reinterpret_cast<BYTE*>(desktop_seed));g.DrawImage(&iconBmp,rect(27,29,37,37));
 txt(g,L"RiOS Desktop",rect(72,28,130,39),16,main,true);
 const wchar_t* names[]={L"Overview",L"Watch Lab",L"Agent",L"Tasks",L"Remote Bridge",L"Settings"};
 for(int i=0;i<6;++i){RectF r=rect(22,94+i*45,180,42);if(nav==i||hover_id==NAV0+i)panel(g,r,21,c(nav==i?0x33363c:0x23262b),c(0x23252a),c(0x898d98,nav==i?115:40));icon(g,i,35,105+i*45,nav==i?blue:muted);txt(g,names[i],rect(65,94+i*45,126,42),15,nav==i?main:muted,nav==i);clickzone(r,NAV0+i);}
 panel(g,rect(28,884,168,47),16,c(0x282930,220),c(0x191a20,225),c(0x494b54,150));
 icon(g,10,38,897,blue);std::wstring ws=workspace_path.empty()?L"Workspace":fs::path(workspace_path).filename().wstring();
 txt(g,ws,rect(64,886,115,27),13,main);txt(g,L"Workspace  ⌄",rect(64,910,115,12),11,faint);clickzone(rect(28,884,168,47),WORK_PICK,!running&&!starting);
 // Status and mode selector: do not claim actual hardware mirroring if not connected.
 panel(g,rect(236,40,353,40),20,c(0x1a2727),c(0x141a1d),c(0x506961,150));glow(g,252,60,15,15,0xa2f7d8,75);
 disk(g,rect(248,56,8,8),online?mint:c(0xd89d75));txt(g,synthetic?L"Native Watch Lab  ·  Experiment":running?L"Native Watch Lab  ·  Live":starting?L"Starting native gateway…":L"Native Watch Lab  ·  Offline",rect(265,40,314,40),14,main);
 panel(g,rect(895,40,169,40),20,c(0x202126),c(0x17181c),c(0x484a52,130));
 if(running||starting){panel(g,rect(synthetic?957:899,44,synthetic?103:57,32),16,c(0x42454b),c(0x292c31),c(0x767a85,95));}
 txt(g,L"Live",rect(899,40,57,40),13,synthetic?muted:main,false,1);txt(g,L"Experiment",rect(957,40,103,40),13,synthetic?main:muted,false,1);
 clickzone(rect(899,40,57,40),SW_LIVE,!starting&&!stopping);clickzone(rect(957,40,103,40),SW_EXP,!starting&&!stopping);
 for(int i=0;i<3;++i){float x=1302+i*46;RectF rr=rect(x,0,42,42);if(hover_id==MINWINDOW+i)panel(g,rr,7,c(i==2?0x733b3f:0x2b2e34),c(0x22242a),c(0,0));if(i==0)line(g,x+17,22,x+26,22,muted);if(i==1){Pen p(muted,1);g.DrawRectangle(&p,rect(x+17,17,9,9));}if(i==2){line(g,x+17,17,x+27,27,muted);line(g,x+27,17,x+17,27,muted);}clickzone(rr,MINWINDOW+i);}
 frame(g);
 panel(g,rect(380,767,540,62),31,c(0x202227,220),c(0x121417,230),c(0x777a84,120));
 txt(g,L"−",rect(387,767,24,62),19,muted,false,1);clickzone(rect(383,767,31,62),MINUS);
 RectF knob=rect(415,776,44,44);LinearGradientBrush kb(knob,c(0x555b65),c(0x22252a),LinearGradientModeForwardDiagonal);g.FillEllipse(&kb,knob);ring(g,knob,c(0x868c96,150),1);
 for(int j=0;j<44;++j){float a=j*6.283185f/44;line(g,437+17*cosf(a),798+17*sinf(a),437+21*cosf(a),798+21*sinf(a),c(0xb9bec8,95),.8f);}
 line(g,437,784,437,790,blue,2);clickzone(knob,CROWN);txt(g,L"+",rect(462,767,28,62),18,muted,false,1);clickzone(rect(461,767,30,62),PLUS);
 line(g,502,783,502,813,c(0x494c54,160));
 icon(g,6,520,788,mint);txt(g,synthetic?L"78 %":L"—",rect(545,767,48,62),14,main);
 icon(g,7,595,788,c(0xea9b99));txt(g,synthetic?L"72 bpm":L"—",rect(620,767,66,62),14,main);
 icon(g,8,687,787,c(0xf2c78a));txt(g,synthetic?L"GPS sim":L"GPS —",rect(709,767,70,62),14,main);
 icon(g,9,778,788,blue);txt(g,online?L"Gateway":L"Offline",rect(800,767,111,62),14,main);
 txt(g,synthetic?L"Native LVGL · simulated sensors · wheel = crown · Space = talk gesture":L"Native LVGL · taps and crown go to the watch · Space = talk gesture",rect(244,836,812,28),13,muted,false,1);
 // Gateway / agent/ approval panel. Data comes from scoped native snapshots.
 panel(g,rect(1088,52,340,896),26,c(0x202329,230),c(0x101215,220),c(0x777b85,130));
 txt(g,L"G A T E W A Y",rect(1110,65,180,26),11,muted,true);
 disk(g,rect(1355,76,7,7),online?mint:c(0xe09f7d));txt(g,online?L"Online":L"Offline",rect(1364,65,43,26),12,online?mint:muted,false,2);
 if(agent.latency_valid&&online){
  if(latency_history.empty()||latency_history.back()!=agent.gateway_latency_ms){latency_history.push_back(agent.gateway_latency_ms);if(latency_history.size()>15)latency_history.erase(latency_history.begin());}
  txt(g,std::to_wstring(agent.gateway_latency_ms),rect(1110,94,82,48),34,main);txt(g,L"ms",rect(1181,115,34,24),12,muted);
 }else{txt(g,L"—",rect(1110,94,80,48),32,main);txt(g,L"ms",rect(1160,115,30,24),12,muted);}
 if(latency_history.size()>1){unsigned hi=std::max(1u,*std::max_element(latency_history.begin(),latency_history.end()));unsigned lo=*std::min_element(latency_history.begin(),latency_history.end());float lastx=1180,lasty=134;for(size_t j=0;j<latency_history.size();j++){float x=1180+185.f*j/(latency_history.size()-1),y=135-30.f*(latency_history[j]-lo)/std::max(1u,hi-lo);if(j)line(g,lastx,lasty,x,y,blue,1.7);lastx=x;lasty=y;}disk(g,rect(lastx-2.5,lasty-2.5,5,5),blue);}
 txt(g,remote_active?wide(origin):running?get(gateway_label):L"Gateway not connected",rect(1110,148,276,27),12,muted,false,0,true);
 button(g,rect(1110,181,296,34),remote_active?ENDREMOTE:REMOTE,remote_active?L"Disconnect remote":L"Connect remote",running&&!remote_busy&&!stopping);
 if(remote_active)button(g,rect(1110,221,296,31),COPY,L"Copy watch pairing",true);else txt(g,L"SSH relay · end-to-end HTTPS",rect(1110,217,296,24),11,faint);
 line(g,1110,257,1406,257,c(0x4b5059,100));
 txt(g,L"A G E N T",rect(1110,267,180,25),11,muted,true);txt(g,agent.model[0]?wide(agent.model):synthetic?L"Pi fixture":L"Model offline",rect(1260,267,146,25),12,muted,false,2);
 const RioTask*t=nullptr;int queued=0;for(unsigned i=0;i<m->task_count;++i){const auto&z=m->tasks[i];if(z.state==RIO_TASK_WAITING)++queued;if(!t||z.state==RIO_TASK_RUNNING&&t->state!=RIO_TASK_RUNNING)t=&z;}
 if(t){txt(g,wide(t->title),rect(1110,294,228,26),15,main,true);txt(g,t->progress>=0?std::to_wstring(t->progress)+L"%":task_state(*t),rect(1340,294,66,26),13,task_color(*t),false,2);progress(g,1110,326,296,t->progress,task_color(*t));txt(g,wide(t->subtitle),rect(1110,336,205,25),11,muted);txt(g,std::to_wstring(queued)+L" queued",rect(1316,336,90,25),11,muted,false,2);}
 else {txt(g,online?L"Ready for your request":L"No active session",rect(1110,295,296,31),16,main,true);progress(g,1110,334,296,-1,blue);txt(g,running?L"Pi Durable · local gateway":L"Start an experiment or live session",rect(1110,346,296,24),12,muted);}
 // Contextual controls without replacing the watch surface.
 if(nav==3){txt(g,L"TASKS",rect(1110,382,296,27),12,muted,true);for(unsigned i=0;i<std::min<unsigned>(m->task_count,4);++i){const auto&task=m->tasks[i];RectF rr=rect(1110,414+i*52,296,46);panel(g,rr,14,c(0x25282e),c(0x1a1c20),c(0x444950,110));disk(g,rect(1121,430+i*52,9,9),task_color(task));txt(g,wide(task.title),rect(1140,417+i*52,190,22),13,main,true);txt(g,task_state(task),rect(1140,439+i*52,190,15),11,muted);clickzone(rr,300+i);}if(!m->task_count)txt(g,L"No tasks yet",rect(1110,416,296,44),14,muted);}
 else if(nav==4){txt(g,L"REMOTE BRIDGE",rect(1110,385,296,28),12,muted,true);txt(g,remote_active?L"Verified public TLS":L"Owner-controlled SSH relay",rect(1110,422,296,28),14,main);button(g,rect(1110,460,296,38),CFG,L"Edit relay configuration");button(g,rect(1110,506,296,38),COPY,L"Copy watch pairing data",remote_active);}
 else if(nav==2){txt(g,L"AGENT CONTROL",rect(1110,385,296,28),12,muted,true);txt(g,synthetic?L"Local Pi fixture · no paid calls":agent.provider_ready?L"Provider ready":L"Provider not ready",rect(1110,422,296,28),14,main);button(g,rect(1110,460,296,38),OPEN_CHAT,L"Open native conversation");button(g,rect(1110,506,296,38),OPEN_WATCH_SETTINGS,L"Agent settings on watch");}
 else if(nav==5){txt(g,L"SETTINGS",rect(1110,385,296,28),12,muted,true);button(g,rect(1110,421,296,38),OPEN_WATCH_SETTINGS,L"Native watch settings");button(g,rect(1110,467,296,38),WORK_PICK,L"Select workspace",!running&&!starting);button(g,rect(1110,513,296,38),STOP_GATEWAY,L"Stop gateway",running&&!stopping);}
 else if(nav==0){txt(g,L"DEVICE OVERVIEW",rect(1110,385,296,28),12,muted,true);txt(g,L"466 × 466  ·  native LVGL",rect(1110,422,296,27),14,main);txt(g,std::to_wstring(m->task_count)+L" tasks  ·  "+(synthetic?L"simulated peripherals":L"live gateway"),rect(1110,450,296,25),12,muted);button(g,rect(1110,490,296,38),OPEN_APPS,L"Open watch applications");}
 // Approval card: exact operations still independently reviewed by real native UI.
 bool pc=pending_review.is_object(),watch=m->approval_valid;
 RectF ar=rect(1100,675,316,260);
 panel(g,ar,22,c(pc||watch?0x302c25:0x1d2425,230),c(0x171a1b,220),c(pc||watch?0xb7996b:0x4b6560,140));
 txt(g,pc?L"P C   A P P R O V A L":watch?L"W A T C H   A P P R O V A L":L"A P P R O V A L S",rect(1118,688,262,26),11,c(pc||watch?0xe6bd85:0xa3c7b9),true);
 if(watch&&!pc){txt(g,std::to_wstring((m->approval.expires_in_ms+999)/1000)+L" s",rect(1350,688,49,26),12,c(0xf1cb95),false,2);txt(g,wide(m->approval.action),rect(1118,716,280,32),17,main,true);txt(g,wide(m->approval.scope),rect(1118,757,280,28),12,muted,false,0,true);txt(g,L"Review the full scope on the watch.",rect(1118,793,280,24),12,muted);button(g,rect(1118,840,280,35),OPEN_WATCH_REVIEW,L"Review on watch",true,1);txt(g,L"Exact approval is handled by native UI",rect(1118,885,280,33),12,muted,false,1);}
 else if(pc){txt(g,L"PC operation needs your review",rect(1118,716,280,32),16,main,true);txt(g,L"Independent of watch approval",rect(1118,752,280,25),12,muted);txt(g,L"Open exact scope before approving",rect(1118,780,280,24),12,muted);button(g,rect(1118,839,280,35),REVIEW,L"Review & approve",true,1);button(g,rect(1118,884,280,35),REJECT,L"Reject",true,2);}
 else{disk(g,rect(1118,730,42,42),c(0x2c403a));line(g,1129,751,1136,758,mint,2);line(g,1136,758,1149,742,mint,2);txt(g,L"You're all caught up",rect(1170,730,224,42),17,main,true);txt(g,L"No operation is waiting for approval.",rect(1118,785,280,28),13,muted);txt(g,L"Watch and PC consent remain separate.",rect(1118,816,280,28),12,faint);button(g,rect(1118,884,280,35),STOP_GATEWAY,L"Stop gateway",running&&!stopping);}
 if(remote_busy)txt(g,L"Verifying SSH / HTTPS…",rect(1110,590,296,32),12,blue);else if(!backend_error.empty())txt(g,backend_error,rect(1110,590,296,65),12,c(0xf0a996));
}
void measure(HWND w){RECT r{};GetClientRect(w,&r);ui_scale=std::max(.1f,std::min((r.right-r.left)/DW,(r.bottom-r.top)/DH));ui_x=(r.right-DW*ui_scale)/2;ui_y=(r.bottom-DH*ui_scale)/2;}
int hit(int x,int y){float xx=(x-ui_x)/ui_scale,yy=(y-ui_y)/ui_scale;for(auto i=hot.rbegin();i!=hot.rend();++i)if(i->enabled&&i->rect.Contains(xx,yy))return i->id;return 0;}
void touch(int x,int y,bool pressed){mx=std::clamp(int((x-ui_x)/ui_scale)-WATCH_X,0,WATCH-1);my=std::clamp(int((y-ui_y)/ui_scale)-WATCH_Y,0,WATCH-1);rio_host::set_pointer(mx,my,pressed);}
void switch_surface(bool live){
 if(starting||stopping)return;
 if(!running){begin(live);return;}
 if(synthetic==!live)return;
 if(MessageBoxW(hwnd,L"Switch mode? The current gateway session will stop. Active tasks may be interrupted.",L"RiOS Desktop",MB_OKCANCEL|MB_ICONWARNING)!=IDOK)return;
 requested_mode=live;mode_change=true;command(STOP);
}
void shell_action(int id){
 if(id>=NAV0&&id<=NAV5){nav=id-NAV0;return;}
 if(id>=300&&id<300+RIO_MAX_TASKS){auto*m=rio_app_model();if(unsigned(id-300)<m->task_count){rio_app_dispatch(RIO_ACT_TASKS,0,nullptr);rio_app_dispatch(RIO_ACT_SELECT_TASK,m->tasks[id-300].id,nullptr);}return;}
 switch(id){
 case SW_LIVE:switch_surface(true);break;case SW_EXP:switch_surface(false);break;
 case OPEN_WATCH_REVIEW:if(rio_app_model()->approval_valid){rio_app_dispatch(RIO_ACT_TASKS,0,nullptr);rio_app_dispatch(RIO_ACT_APPROVAL_VIEW,rio_app_model()->approval.id,nullptr);}break;
 case OPEN_CHAT:rio_app_dispatch(RIO_ACT_CHAT,0,nullptr);break;case OPEN_APPS:rio_app_dispatch(RIO_ACT_APPS,0,nullptr);break;
 case OPEN_WATCH_SETTINGS:rio_app_dispatch(RIO_ACT_AGENT_SETTINGS,0,nullptr);break;
 case STOP_GATEWAY:if(MessageBoxW(hwnd,L"Stop the local gateway? Active tasks may be interrupted.",L"RiOS Desktop",MB_OKCANCEL|MB_ICONWARNING)==IDOK)command(STOP);break;
 case WORK_PICK:if(!running&&!starting){BROWSEINFOW bi{};bi.hwndOwner=hwnd;bi.lpszTitle=L"Select the owner-approved PC workspace";bi.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;auto pid=SHBrowseForFolderW(&bi);if(pid){wchar_t path[MAX_PATH];if(SHGetPathFromIDListW(pid,path)){workspace_path=path;set(workspace_box,workspace_path);}CoTaskMemFree(pid);}}break;
 case MINWINDOW:ShowWindow(hwnd,SW_MINIMIZE);break;case MAXWINDOW:ShowWindow(hwnd,IsZoomed(hwnd)?SW_RESTORE:SW_MAXIMIZE);break;case CLOSEWINDOW:PostMessageW(hwnd,WM_CLOSE,0,0);break;
 default:command(id);break;
 }
}
LRESULT CALLBACK wndproc(HWND w,UINT m,WPARAM a,LPARAM b){
 switch(m){
 case WM_NCCALCSIZE:if(a)return 0;break;
 case WM_NCHITTEST:{POINT pt{GET_X_LPARAM(b),GET_Y_LPARAM(b)};ScreenToClient(w,&pt);RECT rr;GetClientRect(w,&rr);if(!IsZoomed(w)){int e=6;bool l=pt.x<e,r=pt.x>rr.right-e,t=pt.y<e,bot=pt.y>rr.bottom-e;if(t&&l)return HTTOPLEFT;if(t&&r)return HTTOPRIGHT;if(bot&&l)return HTBOTTOMLEFT;if(bot&&r)return HTBOTTOMRIGHT;if(l)return HTLEFT;if(r)return HTRIGHT;if(t)return HTTOP;if(bot)return HTBOTTOM;}if(pt.y<36*ui_scale+ui_y&&pt.x>212*ui_scale+ui_x&&pt.x<1300*ui_scale+ui_x)return HTCAPTION;return HTCLIENT;}
 case WM_GETMINMAXINFO:{auto p=reinterpret_cast<MINMAXINFO*>(b);p->ptMinTrackSize={850,570};return 0;}
 case WM_SIZE:measure(w);InvalidateRect(w,nullptr,FALSE);return 0;
 case WM_ERASEBKGND:return 1;
 case RESPONSE:{std::unique_ptr<std::string> s(reinterpret_cast<std::string*>(b));response(*s);if(mode_change&&!running&&!stopping&&!starting){mode_change=false;begin(requested_mode);}InvalidateRect(w,nullptr,FALSE);return 0;}
 case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(w,&ps);RECT r;GetClientRect(w,&r);if(r.right>0&&r.bottom>0){HDC mem=CreateCompatibleDC(dc);HBITMAP bmp=CreateCompatibleBitmap(dc,r.right,r.bottom);auto old=SelectObject(mem,bmp);{Graphics g(mem);render(g);}BitBlt(dc,0,0,r.right,r.bottom,mem,0,0,SRCCOPY);SelectObject(mem,old);DeleteObject(bmp);DeleteDC(mem);}EndPaint(w,&ps);return 0;}
 case WM_LBUTTONDOWN:{int x=GET_X_LPARAM(b),y=GET_Y_LPARAM(b);float xx=(x-ui_x)/ui_scale-WATCH_X-WATCH/2,yy=(y-ui_y)/ui_scale-WATCH_Y-WATCH/2;if(xx*xx+yy*yy<=WATCH*WATCH/4){SetFocus(w);SetCapture(w);down=true;touch(x,y,true);}else if(int id=hit(x,y))shell_action(id);InvalidateRect(w,nullptr,FALSE);return 0;}
 case WM_MOUSEMOVE:if(down)touch(GET_X_LPARAM(b),GET_Y_LPARAM(b),true);else {int id=hit(GET_X_LPARAM(b),GET_Y_LPARAM(b));if(id!=hover_id){hover_id=id;SetCursor(LoadCursor(nullptr,id?IDC_HAND:IDC_ARROW));InvalidateRect(w,nullptr,FALSE);}}return 0;
 case WM_LBUTTONUP:if(down){touch(GET_X_LPARAM(b),GET_Y_LPARAM(b),false);down=false;ReleaseCapture();}return 0;
 case WM_CAPTURECHANGED:case WM_KILLFOCUS:release_pointer();return 0;
 case WM_MOUSEWHEEL:rio_app_input_crown_turn(GET_WHEEL_DELTA_WPARAM(a)>0?-1:1);return 0;
 case WM_KEYDOWN:if(a==VK_SPACE&&!ptt){ptt=true;rio_app_input_talk(true);}else if(a==VK_RETURN)rio_app_input_crown_click();else if(a==VK_LEFT||a==VK_UP)rio_app_input_crown_turn(-1);else if(a==VK_RIGHT||a==VK_DOWN)rio_app_input_crown_turn(1);return 0;
 case WM_KEYUP:if(a==VK_SPACE&&ptt){ptt=false;rio_app_input_talk(false);}return 0;
 case WM_CLOSE:alive=false;return 0;case WM_DESTROY:PostQuitMessage(0);return 0;
 }
 return DefWindowProcW(w,m,a,b);
}
void set_clock(){auto utc=std::time(nullptr);auto l=*std::localtime(&utc),g=*std::gmtime(&utc);g.tm_isdst=l.tm_isdst;int off=int(std::difftime(std::mktime(&l),std::mktime(&g))/60);rio_app_set_utc_time(int64_t(utc),int16_t(std::clamp(off,-840,840)));}
void load_prefs(){
  fs::path p=data_root/L"watch-prefs.bin";
  if(!fs::is_regular_file(p))return;
  std::ifstream f(p,std::ios::binary);std::array<uint8_t,RIO_DAILY_RECORD_BYTES> b{};RioDailySettings d{};
  if(f.read(reinterpret_cast<char*>(b.data()),b.size())&&f.peek()==EOF&&rio_daily::prefs_decode(b.data(),b.size(),d))rio_app_set_daily_settings(d);
  else MessageBoxW(hwnd,L"Saved watch preferences are invalid; defaults will be used.",L"RiOS Desktop",MB_OK|MB_ICONWARNING);
}
void save_prefs(){
  std::array<uint8_t,RIO_DAILY_RECORD_BYTES> b{};auto d=rio_app_get_daily_settings();
  if(!rio_daily::prefs_encode(d,b.data(),b.size()))return;
  auto p=data_root/L"watch-prefs.bin",tmp=data_root/L"watch-prefs.tmp";
  {std::ofstream f(tmp,std::ios::binary|std::ios::trunc);f.write(reinterpret_cast<char*>(b.data()),b.size());if(!f)return;}
  MoveFileExW(tmp.c_str(),p.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
void tick(uint32_t dt){if(gateway)gateway->pump();rio_app_tick(dt);
 if(synthetic&&GetTickCount64()-last_sensor>=1000){
  last_sensor=GetTickCount64();RioLocalSensors s{};s.valid=RIO_SENSOR_BATTERY|RIO_SENSOR_CHARGING|RIO_SENSOR_ACCEL|RIO_SENSOR_NOISE|RIO_SENSOR_HEART|RIO_SENSOR_SPO2|RIO_SENSOR_STEPS;
  s.battery_pct=78;s.charging=false;s.accel_z_g=1;s.noise_dbfs=-24;s.heart_bpm=72;s.spo2_pct=98;s.steps_today=1234;rio_app_set_local_sensors(&s);
  auto gen=rio_app_fitness_requested_generation();
  if(rio_app_fitness_requested_gps()==RIO_GPS_LOCAL&&gen){if(gen!=last_gps_generation){last_gps_generation=gen;gps_index=0;}
   RioGpsFix f{1000000+gps_index*12,1000000+gps_index*3,int64_t(std::time(nullptr)),100,200,8,true};
   if(rio_app_submit_gps_fix_scoped(RIO_GPS_LOCAL,gen,&f))++gps_index;
  }
 }
}
void self_test(){
 if(smoke_dir.empty())return;auto now=std::chrono::steady_clock::now();
 if(now-smoke_start>std::chrono::seconds(50)){exit_code=2;alive=false;return;}
 if(smoke_step==0&&gateway&&rio_app_model()->online){
   rio_host::snapshot((smoke_dir/L"native-home.png").u8string());rio_app_dispatch(RIO_ACT_CHAT,0,nullptr);rio_host::advance(80,tick);rio_app_set_chat_draft("hash report.txt");rio_app_chat_send();smoke_step=1;
 }else if(smoke_step==1&&rio_app_model()->approval_valid){
   auto p=rio_app_model()->approval.id;rio_app_dispatch(RIO_ACT_TASKS,0,nullptr);rio_app_dispatch(RIO_ACT_APPROVAL_VIEW,p,nullptr);rio_host::advance(200,tick);rio_host::snapshot((smoke_dir/L"native-review.png").u8string());
   // Actual touch event forwarded to the same native approval surface.
   rio_host::set_pointer(233,258,true);rio_host::advance(80,tick);rio_host::set_pointer(233,258,false);rio_host::advance(120,tick);smoke_step=2;
 }else if(smoke_step==2){
   const auto*m=rio_app_model();bool done=false;for(unsigned i=0;i<m->task_count;++i)if(m->tasks[i].state==RIO_TASK_DONE)done=true;
   if(done){rio_host::snapshot((smoke_dir/L"native-task.png").u8string());std::ofstream f(smoke_dir/L"selftest.json");f<<"{\"native_lvgl\":true,\"gateway\":true,\"pi_fixture\":true,\"approved_hash_completed\":true}\n";alive=false;}
 }
}
}
int WINAPI WinMain(HINSTANCE h,HINSTANCE,LPSTR,int){
 try{
  wchar_t exe[32768];GetModuleFileNameW(nullptr,exe,32768);appdir=fs::path(exe).parent_path();
  PWSTR lp=nullptr;if(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&lp)!=S_OK)throw std::runtime_error("LocalAppData unavailable");data_root=fs::path(lp)/L"RiOSDesktop";CoTaskMemFree(lp);
  int n=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&n);
  if(n==3&&std::wstring(argv[1])==L"--self-test"){smoke_dir=fs::absolute(argv[2]);fs::create_directories(smoke_dir);data_root=smoke_dir/L"data";}LocalFree(argv);
  fs::create_directories(data_root/L"Workspace");fs::create_directories(data_root);config_path=(data_root/L"remote.json").wstring();
  if(!rio_host::init()||!pack.open((appdir/L"rio_svg_assets.bin").u8string()))throw std::runtime_error("Missing native asset pack");
  rio_app_init(false);load_prefs();set_clock();rio_host::advance(250,tick);rio_host::refresh();
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  GdiplusStartupInput gdip; if(GdiplusStartup(&gdip_token,&gdip,nullptr)!=Ok)throw std::runtime_error("GDI+ initialization failed");
  auto fontfile=appdir/L"GoogleSans-Regular.ttf";if(fs::is_regular_file(fontfile)){private_fonts.AddFontFile(fontfile.c_str());auto boldfile=appdir/L"GoogleSans-Bold.ttf";if(fs::is_regular_file(boldfile))private_fonts.AddFontFile(boldfile.c_str());INT n=0;FontFamily ff;private_fonts.GetFamilies(1,&ff,&n);if(n){wchar_t name[LF_FACESIZE]{};ff.GetFamilyName(name);family=std::make_unique<FontFamily>(name,&private_fonts);}}
  bg=CreateSolidBrush(BG);card=CreateSolidBrush(CARD);
  WNDCLASSEXW wc{};wc.cbSize=sizeof wc;wc.hInstance=h;wc.lpfnWndProc=wndproc;wc.lpszClassName=L"RiOSDesktopNative";wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.hbrBackground=bg;RegisterClassExW(&wc);
  RECT wa{};SystemParametersInfoW(SPI_GETWORKAREA,0,&wa,0);int ww=std::min(1440L,wa.right-wa.left-32),hh=std::min(960L,wa.bottom-wa.top-32);
  hwnd=CreateWindowExW(0,wc.lpszClassName,L"RiOS Desktop",WS_POPUP|WS_THICKFRAME|WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX,wa.left+(wa.right-wa.left-ww)/2,wa.top+(wa.bottom-wa.top-hh)/2,ww,hh,nullptr,nullptr,h,nullptr);
  if(!hwnd)throw std::runtime_error("Window creation failed");init_controls();workspace_path=get(workspace_box);measure(hwnd);ShowWindow(hwnd,SW_SHOW);UpdateWindow(hwnd);
  if(!launch_backend())throw std::runtime_error("Bundled gateway runtime failed to start");
  smoke_start=last_tick=last_poll=std::chrono::steady_clock::now();
  begin(false);
  while(alive){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){if(msg.message==WM_QUIT){alive=false;break;}TranslateMessage(&msg);DispatchMessageW(&msg);}
   auto now=std::chrono::steady_clock::now();auto dt=std::chrono::duration_cast<std::chrono::milliseconds>(now-last_tick).count();
   if(dt>=8){last_tick=now;rio_host::advance(uint32_t(std::min<int64_t>(dt,50)),tick);static ULONGLONG redraw=0;auto paintNow=GetTickCount64();if(paintNow-redraw>=32&&rio_host::flush_count()!=last_frame){redraw=paintNow;InvalidateRect(hwnd,nullptr,FALSE);}self_test();}
   if(!starting&&!stopping&&!status_pending&&now-last_poll>std::chrono::seconds(1)){last_poll=now;status_pending=write_line({{"op","status"}});}
   Sleep(5);
  }
  save_prefs();shutdown_backend();DestroyWindow(hwnd);rio_host::shutdown();
  for(auto f:{font,font_small,font_title})if(f)DeleteObject(f);DeleteObject(bg);DeleteObject(card);return exit_code;
 }catch(const std::exception&e){shutdown_backend();if(!smoke_dir.empty()){std::ofstream f(smoke_dir/L"error.txt");f<<e.what();}else MessageBoxW(hwnd,wide(e.what()).c_str(),L"RiOS Desktop",MB_ICONERROR);return 1;}
}
