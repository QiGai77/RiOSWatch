#pragma once
#include "lvgl.h"
#include "rio_theme.h"
#include "../assets/rio_liquid_lens.h"
// Clear glass approximation for an embedded software renderer: an optically
// modeled transparent rim/face, real moving halo beneath it, and preblurred
// background ornaments. No full scene framebuffer readback or GPU dependency.
namespace rio_glass {
inline void install(lv_obj_t* panel,bool compact=false){
 auto*edge=lv_image_create(panel);lv_image_set_src(edge,compact?&rio_liquid::pill:&rio_liquid::lens);
 lv_obj_set_style_image_recolor(edge,lv_color_hex(0xD8E3ED),0);lv_obj_set_style_image_recolor_opa(edge,LV_OPA_COVER,0);lv_image_set_pivot(edge,0,0);lv_obj_set_pos(edge,0,0);
 lv_obj_remove_flag(edge,LV_OBJ_FLAG_CLICKABLE);lv_obj_remove_flag(edge,LV_OBJ_FLAG_SCROLLABLE);
}
inline void panel(lv_obj_t* obj,uint32_t tint,uint32_t rim,bool compact=false){
 // A dark neutral glass body, gently tinted by the actual activity.
 auto mix=[](uint32_t a,uint32_t b,unsigned f){uint32_t r=0;for(int shift=0;shift<24;shift+=8)r|=((((a>>shift)&255)*(256-f)+((b>>shift)&255)*f)/256)<<shift;return r;};
 bool light=rio_theme::light();
 lv_obj_set_style_bg_color(obj,rio_theme::color(mix(0x131519,tint,65)),0);
 lv_obj_set_style_bg_opa(obj,light?LV_OPA_80:(compact?218:191),0);
 lv_obj_set_style_bg_grad_color(obj,rio_theme::color(0x101114),0);
 lv_obj_set_style_bg_grad_dir(obj,LV_GRAD_DIR_NONE,0);
 lv_obj_set_style_bg_main_stop(obj,0,0);lv_obj_set_style_bg_grad_stop(obj,210,0);
 lv_obj_set_style_border_width(obj,1,0);lv_obj_set_style_border_color(obj,rio_theme::color(mix(0x2B2E34,rim,72)),0);lv_obj_set_style_border_opa(obj,LV_OPA_80,0);
 lv_obj_set_style_shadow_width(obj,0,0);
 auto*edge=lv_obj_get_child(obj,0);
 if(edge){
  lv_obj_set_style_image_opa(edge,compact?92:84,0);
  const int w=lv_obj_get_style_width(obj,LV_PART_MAIN),h=lv_obj_get_style_height(obj,LV_PART_MAIN);
  const int sw=compact?236:340,sh=compact?48:310;
  lv_image_set_scale_x(edge,(w*256+sw/2)/sw);lv_image_set_scale_y(edge,(h*256+sh/2)/sh);
  lv_obj_set_pos(edge,0,0);
 }
}
}
