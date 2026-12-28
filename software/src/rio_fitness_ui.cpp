#include "rio_fitness_ui.h"
#include "rio_theme.h"
#include "rio_app.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <ctime>
#include <new>
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_26)
LV_FONT_DECLARE(rio_google_sans_42)
namespace {
constexpr uint32_t BG=0,CARD=0x17191D,BLUE=0xADC6F9,GREEN=0xAED8B0,TEXT=0xF6F3F8,MUTED=0xA5A2AA,PINK=0xF59A9E;
const lv_font_t* font(unsigned n){return n<=16?&rio_google_sans_16:n<=20?&rio_google_sans_20:n<=28?&rio_google_sans_bold_26:&rio_google_sans_42;}
struct Binding{RioCallbacks cb;uint32_t op;};
struct View{
 lv_obj_t* root=nullptr,*body=nullptr,*label[8]{},*buttons[7]{},*bt[7]{};
 lv_obj_t* route=nullptr;bool workout=false,history=false,confirm=false;uint32_t route_id=0;
 RioCallbacks cb{};Binding bindings[7]{};
 lv_point_precise_t points[RIO_FITNESS_POINTS]{};
};
void style(lv_obj_t*o,uint32_t color,int rad){lv_obj_remove_style_all(o);lv_obj_set_style_bg_color(o,rio_theme::color(color),0);lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);lv_obj_set_style_radius(o,rad,0);lv_obj_set_style_border_width(o,0,0);lv_obj_set_style_pad_all(o,0,0);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);}
lv_obj_t* box(lv_obj_t*p,int x,int y,int w,int h,uint32_t col=BG,int radius=0){auto*o=lv_obj_create(p);style(o,col,radius);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);return o;}
lv_obj_t* label(lv_obj_t*p,int x,int y,int w,unsigned size,uint32_t col){auto*l=lv_label_create(p);lv_obj_set_pos(l,x,y);lv_obj_set_width(l,w);lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);lv_obj_set_style_text_color(l,rio_theme::color(col),0);lv_obj_set_style_text_font(l,font(size),0);lv_label_set_long_mode(l,LV_LABEL_LONG_CLIP);return l;}
void txt(lv_obj_t*l,const char*s){if(l&&strcmp(lv_label_get_text(l),s?s:""))lv_label_set_text(l,s?s:"");}
void enable(lv_obj_t*o,bool status){if(o){if(status)lv_obj_remove_state(o,LV_STATE_DISABLED);else lv_obj_add_state(o,LV_STATE_DISABLED);}}
void click(lv_event_t* e){auto*b=static_cast<Binding*>(lv_event_get_user_data(e));if(lv_event_get_code(e)==LV_EVENT_CLICKED&&b&&b->cb.dispatch)b->cb.dispatch(RIO_ACT_APP_ACTION,b->op,b->cb.ctx);}
void btn(View*v,unsigned slot,int x,int y,int w,int h,unsigned op,bool primary){auto*o=lv_button_create(v->body);style(o,primary?BLUE:CARD,h/2);lv_obj_set_pos(o,x,y);lv_obj_set_size(o,w,h);lv_obj_set_style_bg_color(o,rio_theme::color(0x23242A),LV_STATE_DISABLED);auto*l=lv_label_create(o);lv_obj_set_style_text_color(l,rio_theme::color(primary?0x112A4B:TEXT),0);lv_obj_set_style_text_color(l,rio_theme::color(MUTED),LV_STATE_DISABLED);lv_obj_set_style_text_font(l,font(20),0);lv_obj_center(l);v->buttons[slot]=o;v->bt[slot]=l;v->bindings[slot]={v->cb,((uint32_t(v->workout?RIO_APP_WORKOUT:RIO_APP_HEALTH_HISTORY)<<16)|op)};lv_obj_add_event_cb(o,click,LV_EVENT_CLICKED,&v->bindings[slot]);}
const char* sport(unsigned m){return m==RIO_WORKOUT_RUN?"Run":m==RIO_WORKOUT_CYCLE?"Cycle":"Walk";}
const char* source(unsigned m){return m==RIO_GPS_LOCAL?"Local GPS":m==RIO_GPS_PAIRED?"Paired GPS":"Indoor";}
void dur(char*b,size_t n,uint32_t s){snprintf(b,n,"%02lu:%02lu:%02lu",(unsigned long)(s/3600),(unsigned long)(s/60%60),(unsigned long)(s%60));}
void destroy(lv_event_t*e){if(lv_event_get_code(e)==LV_EVENT_DELETE)delete static_cast<View*>(lv_event_get_user_data(e));}
void build(View*v,const RioModel*m){if(v->body)lv_obj_delete(v->body);v->body=box(v->root,0,0,466,340);lv_obj_set_style_bg_opa(v->body,LV_OPA_TRANSP,0);memset(v->label,0,sizeof v->label);memset(v->buttons,0,sizeof v->buttons);memset(v->bt,0,sizeof v->bt);v->route=nullptr;v->route_id=UINT32_MAX;
 const auto&f=m->fitness;v->history=f.history_open;v->confirm=f.clear_confirm;
 if(v->workout){
  if(v->history){
    v->label[0]=label(v->body,63,0,340,20,BLUE);v->label[1]=label(v->body,65,25,336,20,TEXT);
    v->route=box(v->body,98,55,270,128,CARD,20);v->label[2]=label(v->body,72,194,322,16,MUTED);
    btn(v,0,80,230,91,50,7,false);btn(v,1,175,230,116,50,5,true);btn(v,2,295,230,91,50,6,false);
  }else{
    v->label[0]=label(v->body,53,2,198,40,GREEN);v->label[1]=label(v->body,58,54,190,20,TEXT);
    v->label[2]=label(v->body,54,88,195,16,MUTED);lv_label_set_long_mode(v->label[2],LV_LABEL_LONG_WRAP);v->label[3]=label(v->body,58,122,346,16,MUTED);
    v->route=box(v->body,260,5,145,110,0x101714,28);
    btn(v,0,65,155,157,51,4,false);btn(v,1,244,155,157,51,3,false);
    btn(v,2,65,216,157,55,1,true);btn(v,3,244,216,157,55,2,false);
    btn(v,4,142,280,182,44,5,false);
  }
 }else if(v->confirm){
   v->label[0]=label(v->body,62,30,342,28,PINK);v->label[1]=label(v->body,72,99,322,20,MUTED);lv_label_set_long_mode(v->label[1],LV_LABEL_LONG_WRAP);
   txt(v->label[0],"Clear records?");txt(v->label[1],"Deletes local workout routes, health samples, sleep intervals. Recording stops.");
   btn(v,0,75,220,150,59,4,false);btn(v,1,241,220,150,59,3,true);txt(v->bt[0],"Cancel");txt(v->bt[1],"Clear");
 }else{
   v->label[0]=label(v->body,62,5,342,20,BLUE);v->label[1]=label(v->body,64,42,338,20,TEXT);
   v->label[2]=label(v->body,64,77,338,20,TEXT);v->label[3]=label(v->body,64,112,338,20,TEXT);
   v->label[4]=label(v->body,62,148,342,16,MUTED);v->label[5]=label(v->body,62,178,342,16,MUTED);
   btn(v,0,75,222,152,60,1,true);btn(v,1,239,222,152,60,2,false);
 }
}
void route(View*v,uint32_t id){
 if(!v->route||id==v->route_id)return;v->route_id=id;lv_obj_clean(v->route);
 RioRoutePoint pts[RIO_FITNESS_POINTS]{};size_t n=rio_app_fitness_copy_route(pts,RIO_FITNESS_POINTS);
 lv_obj_update_layout(v->route);const int w=lv_obj_get_width(v->route),h=lv_obj_get_height(v->route);
 if(n<2){txt(label(v->route,4,h/2-10,w-8,16,MUTED),n?"One fix":"No GPS route");return;}
 double xs[RIO_FITNESS_POINTS],ys[RIO_FITNESS_POINTS];double minx=1e20,maxx=-1e20,miny=1e20,maxy=-1e20;
 double lon=pts[0].lon_e6;const double stretch=std::max(.1,cos(pts[0].lat_e6*1e-6*0.01745329252));
 for(size_t i=0;i<n;i++){double delta=pts[i].lon_e6-lon;while(delta>180000000)delta-=360000000;while(delta< -180000000)delta+=360000000;xs[i]=delta*stretch;ys[i]=pts[i].lat_e6;minx=std::min(minx,xs[i]);maxx=std::max(maxx,xs[i]);miny=std::min(miny,ys[i]);maxy=std::max(maxy,ys[i]);}
 double scale=std::min((w-24.)/std::max(maxx-minx,1.),(h-24.)/std::max(maxy-miny,1.));double cx=(minx+maxx)/2,cy=(miny+maxy)/2;
 for(size_t i=0;i<n;i++){v->points[i].x=int(w/2+(xs[i]-cx)*scale);v->points[i].y=int(h/2-(ys[i]-cy)*scale);}
 for(size_t first=0;first<n;){size_t end=first+1;while(end<n&&!pts[end].break_before)++end;if(end-first>1){auto*l=lv_line_create(v->route);lv_line_set_points(l,v->points+first,end-first);lv_obj_set_pos(l,0,0);lv_obj_set_size(l,w,h);lv_obj_set_style_line_color(l,rio_theme::color(GREEN),0);lv_obj_set_style_line_width(l,4,0);lv_obj_set_style_line_rounded(l,true,0);}else{auto*dot=box(v->route,int(v->points[first].x)-3,int(v->points[first].y)-3,6,6,GREEN,3);lv_obj_remove_flag(dot,LV_OBJ_FLAG_CLICKABLE);}first=end;}
 auto* start=box(v->route,int(v->points[0].x)-4,int(v->points[0].y)-4,8,8,GREEN,4);lv_obj_remove_flag(start,LV_OBJ_FLAG_CLICKABLE);
 auto* finish=box(v->route,int(v->points[n-1].x)-5,int(v->points[n-1].y)-5,10,10,TEXT,5);lv_obj_remove_flag(finish,LV_OBJ_FLAG_CLICKABLE);
}
void update(View*v,const RioModel*m){auto&f=m->fitness;if((v->history!=f.history_open&&v->workout)||(v->confirm!=f.clear_confirm&&!v->workout))build(v,m);char b[100],d[24];
 if(v->workout){
   if(v->history){const auto&s=f.history;if(f.workout_count){snprintf(b,sizeof b,"%s | %u of %u",sport(s.type),unsigned(f.history_index)+1,unsigned(f.workout_count));txt(v->label[0],b);dur(d,sizeof d,s.active_seconds);if(s.distance_valid)snprintf(b,sizeof b,"%.2f km  |  %s",s.distance_cm/100000.,d);else snprintf(b,sizeof b,"-- km  |  %s",d);txt(v->label[1],b);snprintf(b,sizeof b,"%u fixes / %u gaps%s",s.points,s.gaps,s.route_reduced?" / reduced":"");txt(v->label[2],b);route(v,s.id);}
   else{txt(v->label[0],"No workouts");txt(v->label[1],"Complete a workout first");txt(v->label[2],"Local records only");route(v,0);}
   txt(v->bt[0],"Prev");txt(v->bt[1],"Back");txt(v->bt[2],"Next");enable(v->buttons[0],f.history_index>0);enable(v->buttons[2],f.history_index+1<f.workout_count);return;}
   const auto&s=f.current;route(v,s.id ^ (s.active_seconds*131u) ^ (s.points*65537u));if(s.distance_valid)snprintf(b,sizeof b,"%.2f km",s.distance_cm/100000.);else snprintf(b,sizeof b,"-- km");txt(v->label[0],b);dur(d,sizeof d,s.active_seconds);txt(v->label[1],d);
   if(f.speed_valid&&f.pace_valid)snprintf(b,sizeof b,"%.1f km/h  |  %lu:%02lu /km",f.speed_cms*.036,(unsigned long)(f.pace_sec_km/60),(unsigned long)(f.pace_sec_km%60));else if(f.speed_valid)snprintf(b,sizeof b,"%.1f km/h  |  -- /km",f.speed_cms*.036);else if(f.pace_valid)snprintf(b,sizeof b,"-- km/h  |  %lu:%02lu /km",(unsigned long)(f.pace_sec_km/60),(unsigned long)(f.pace_sec_km%60));else snprintf(b,sizeof b,"-- km/h  |  -- /km");txt(v->label[2],b);
   if(s.gaps)snprintf(b,sizeof b,"%u GPS gaps - partial distance",unsigned(s.gaps));else if(s.steps_valid)snprintf(b,sizeof b,"%lu steps | %s",(unsigned long)s.steps,f.fix_valid?"GPS ready":f.selected?"GPS waiting":"Indoor");else snprintf(b,sizeof b,"%s",f.status);txt(v->label[3],b);
   txt(v->bt[0],sport(f.mode));txt(v->bt[1],source(f.selected));txt(v->bt[2],f.state==RIO_WORKOUT_IDLE?"Start":f.state==RIO_WORKOUT_RUNNING?"Pause":"Resume");txt(v->bt[3],"Finish");txt(v->bt[4],"History");
   bool idle=f.state==RIO_WORKOUT_IDLE;enable(v->buttons[0],idle);enable(v->buttons[1],idle&&f.sources);enable(v->buttons[2],f.state!=RIO_WORKOUT_PAUSED||!f.selected||(f.sources&f.selected));enable(v->buttons[3],!idle);enable(v->buttons[4],idle);return;
 }
 if(v->confirm)return;auto&h=f.health_latest;if(f.health_count){std::time_t stamp=std::time_t(h.utc_seconds+int64_t(h.offset_minutes)*60);auto*t=std::gmtime(&stamp);if(t)snprintf(b,sizeof b,"Last sample %02d/%02d %02d:%02d",t->tm_mon+1,t->tm_mday,t->tm_hour,t->tm_min);else snprintf(b,sizeof b,"Last recorded sample");}else snprintf(b,sizeof b,"No recorded sensor samples");txt(v->label[0],b);
 if(h.mask&RIO_SENSOR_HEART)snprintf(b,sizeof b,"Heart rate   %.1f bpm",h.heart_tenths/10.);else snprintf(b,sizeof b,"Heart rate   -- bpm");txt(v->label[1],b);
 if(h.mask&RIO_SENSOR_SPO2)snprintf(b,sizeof b,"SpO2   %.1f%%",h.spo2_tenths/10.);else snprintf(b,sizeof b,"SpO2   --%%");txt(v->label[2],b);
 if(h.mask&RIO_SENSOR_STEPS)snprintf(b,sizeof b,"Steps that day   %lu",(unsigned long)h.steps_today);else snprintf(b,sizeof b,"Steps   --");txt(v->label[3],b);
 if(f.sleep_valid)snprintf(b,sizeof b,"Reported sleep 24h: %luh %lum",(unsigned long)(f.sleep_seconds_24h/3600),(unsigned long)(f.sleep_seconds_24h/60%60));else snprintf(b,sizeof b,"Sleep estimate unavailable");txt(v->label[4],b);
 txt(v->label[5],f.storage_error?"Storage error":f.storage_available?"Local storage / sensor estimates":"Memory only / sensor estimates");
 txt(v->bt[0],f.health_logging?"Stop log":"Start log");txt(v->bt[1],"Clear");enable(v->buttons[0],!m->demo);enable(v->buttons[1],!m->demo&&f.state==RIO_WORKOUT_IDLE);
}
}
lv_obj_t* rio_fitness_view_create(lv_obj_t*p,const RioModel*m,RioCallbacks cb,bool workout){auto*v=new(std::nothrow) View;if(!v)return nullptr;v->cb=cb;v->workout=workout;v->root=box(p,0,122,466,330);lv_obj_set_style_bg_opa(v->root,LV_OPA_TRANSP,0);lv_obj_set_user_data(v->root,v);lv_obj_add_event_cb(v->root,destroy,LV_EVENT_DELETE,v);build(v,m);update(v,m);return v->root;}
void rio_fitness_view_refresh(lv_obj_t*o,const RioModel*m){auto*v=o?static_cast<View*>(lv_obj_get_user_data(o)):nullptr;if(v&&m)update(v,m);}
