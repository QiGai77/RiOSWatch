#pragma once
// Original 24px outline glyphs drawn directly by LVGL, no images or icon font.
#include <initializer_list>
#include "rio_ui.h"
namespace rio_launcher {
inline void draw_icon(lv_event_t* e){
 auto* target=static_cast<lv_obj_t*>(lv_event_get_target(e));auto* layer=lv_event_get_layer(e);
 if(!layer||!target)return;
 lv_area_t a;lv_obj_get_coords(target,&a);const int x=a.x1+9,y=a.y1+9;
 const auto ink=lv_color_hex(rio_theme::light()?0xFFFFFF:0x172737);
 auto ln=[&](int ax,int ay,int bx,int by){lv_draw_line_dsc_t d;lv_draw_line_dsc_init(&d);d.color=ink;d.opa=LV_OPA_COVER;d.width=2;d.round_start=d.round_end=1;d.p1={x+ax,y+ay};d.p2={x+bx,y+by};lv_draw_line(layer,&d);};
 auto rect=[&](int ax,int ay,int w,int h,int r=2,bool fill=false){lv_draw_rect_dsc_t d;lv_draw_rect_dsc_init(&d);d.bg_color=ink;d.bg_opa=fill?LV_OPA_COVER:LV_OPA_TRANSP;d.border_color=ink;d.border_width=2;d.border_opa=LV_OPA_COVER;d.radius=r;lv_area_t b={x+ax,y+ay,x+ax+w-1,y+ay+h-1};lv_draw_rect(layer,&d,&b);};
 auto ring=[&](int cx,int cy,int r){rect(cx-r,cy-r,2*r+1,2*r+1,r);};
 auto dot=[&](int cx,int cy){rect(cx-1,cy-1,3,3,1,true);};
 auto clock=[&](){ring(12,12,9);ln(12,6,12,12);ln(12,12,16,14);};
 switch(static_cast<RioApp>(uintptr_t(lv_event_get_user_data(e)))){
 case RIO_APP_CLOCK:clock();break;
 case RIO_APP_CALENDAR:rect(3,5,19,17,3);ln(7,2,7,8);ln(17,2,17,8);ln(3,10,21,10);dot(8,15);dot(15,15);break;
 case RIO_APP_ALARM:ring(12,13,8);ln(12,8,12,13);ln(12,13,16,15);ln(3,5,7,2);ln(17,2,21,5);ln(7,20,5,23);ln(17,20,19,23);break;
 case RIO_APP_TIMER:ring(12,13,8);ln(12,13,12,7);ln(12,2,12,5);ln(8,2,16,2);break;
 case RIO_APP_STOPWATCH:ring(12,13,8);ln(12,13,16,9);ln(9,2,15,2);ln(12,2,12,5);ln(18,6,21,3);break;
 case RIO_APP_WORLD_CLOCK:ring(12,12,9);ln(3,12,21,12);ln(5,7,19,7);ln(5,17,19,17);ln(12,3,12,21);break;
 case RIO_APP_NOTIFICATIONS:ln(4,17,20,17);ln(6,17,8,13);ln(8,13,8,8);ln(8,8,12,4);ln(12,4,16,8);ln(16,8,16,13);ln(16,13,18,17);ln(10,21,14,21);break;
 case RIO_APP_AUTOMATIONS:rect(4,4,16,17,3);ln(7,2,7,6);ln(17,2,17,6);ln(7,10,17,10);ln(12,12,12,16);ln(12,16,16,16);break;
 case RIO_APP_SKILLS:rect(4,3,16,18,3);ln(8,7,16,7);ln(8,11,16,11);ln(8,15,13,15);break;
 case RIO_APP_CONNECTORS:rect(3,3,7,7,2);rect(15,14,7,7,2);ln(10,6,17,6);ln(17,6,17,14);dot(17,6);break;
 case RIO_APP_PHONE:rect(6,2,13,20,3);ln(10,5,15,5);dot(12,19);break;
 case RIO_APP_MUSIC:case RIO_APP_LOCAL_MUSIC:ln(9,5,9,17);ln(9,5,20,2);ln(20,2,20,14);rect(3,16,7,5,2,true);rect(14,13,7,5,2,true);if(uintptr_t(lv_event_get_user_data(e))==RIO_APP_LOCAL_MUSIC)ln(5,23,19,23);break;
 case RIO_APP_FILES:ln(2,7,2,20);ln(2,20,22,20);ln(22,20,22,8);ln(22,8,12,8);ln(12,8,9,5);ln(9,5,2,5);ln(2,5,2,7);break;
 case RIO_APP_MINI_APPS:for(int i=0;i<4;i++)rect(3+10*(i%2),3+10*(i/2),8,8,2);break;
 case RIO_APP_HEALTH:ln(2,11,6,11);ln(6,11,8,5);ln(8,5,12,19);ln(12,19,15,9);ln(15,9,18,11);ln(18,11,22,11);break;
 case RIO_APP_WORKOUT:ring(16,4,2);ln(14,8,10,12);ln(10,12,5,10);ln(14,8,19,13);ln(10,12,15,17);ln(15,17,19,22);ln(10,12,8,20);ln(8,20,3,22);break;
 case RIO_APP_HEALTH_HISTORY:rect(4,3,17,19,2);ln(8,8,17,8);ln(8,12,17,12);ln(8,16,14,16);break;
 case RIO_APP_LEVEL:rect(3,7,19,10,4);ln(9,7,9,17);ln(15,7,15,17);ring(12,12,2);break;
 case RIO_APP_NOISE:for(int i=0;i<5;i++){int h=(i==2?18:i==0||i==4?6:12);ln(4+i*4,12-h/2,4+i*4,12+h/2);}break;
 case RIO_APP_WEATHER:ring(10,10,5);ln(10,1,10,3);ln(1,10,3,10);ln(17,10,20,10);ln(10,17,10,20);ln(4,4,6,6);ln(14,14,17,17);break;
 case RIO_APP_CALCULATOR:rect(4,2,16,20,3);ln(7,8,17,8);for(int yy:{12,17})for(int xx:{8,12,16})dot(xx,yy);break;
 case RIO_APP_FLASHLIGHT:ln(7,3,17,3);ln(7,3,7,8);ln(17,3,17,8);ln(7,8,10,12);ln(17,8,14,12);rect(10,12,5,10,2);ln(4,1,3,4);ln(20,1,21,4);break;
 case RIO_APP_CAMERA:rect(3,6,19,14,3);rect(8,3,8,4,2);ring(12,13,4);break;
 case RIO_APP_SETTINGS:ring(12,12,5);ring(12,12,2);for(int i=0;i<4;i++){int dx=i==0?1:i==1?-1:0,dy=i==2?1:i==3?-1:0;ln(12+dx*7,12+dy*7,12+dx*10,12+dy*10);}break;
 case RIO_APP_CONTROLS:ln(3,6,21,6);ln(3,12,21,12);ln(3,18,21,18);rect(7,3,4,6,1,true);rect(14,9,4,6,1,true);rect(9,15,4,6,1,true);break;
 case RIO_APP_BATTERY:rect(3,7,17,11,2);ln(22,10,22,15);ln(11,9,8,13);ln(8,13,13,13);ln(13,13,10,16);break;
 case RIO_APP_ABOUT:ring(12,12,9);dot(12,7);ln(12,11,12,17);break;
 }
}
}
