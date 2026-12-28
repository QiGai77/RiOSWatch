#pragma once
#include "lvgl.h"
#include <cstdint>
#include <cstddef>
namespace rio_svg_native {
enum Kind:uint8_t {BOX,BUTTON,GRAD,HIT,ART,LABEL};
struct Node {Kind kind;int16_t x,y,w,h;uint32_t color,gradient,border;uint8_t opa,radius;uint16_t index;const char* text;const char* semantic;const char* action;const char* slot;};
struct Asset{uint16_t w,h;uint32_t offset,compressed_size,raw_size;uint8_t format=0;};
struct Screen{const char* id;const Node* nodes;unsigned count;};
extern const Screen screens[]; extern const unsigned screen_count;
extern const Asset assets[]; extern const unsigned asset_count;
extern const lv_font_t* const fonts[];
// Asset pack may reside in flash partition, SD, or native host file. It is never a full-screen screenshot.
bool decode_lz4(const uint8_t* source,size_t length,uint8_t* destination,size_t capacity);
typedef bool(*ReadAsset)(uint32_t offset,uint8_t* to,size_t len,void* ctx);
typedef void(*ActionHandler)(const char* action,lv_event_code_t event,void* ctx);
struct Config{ReadAsset read;void* read_ctx;ActionHandler action;void* action_ctx;bool design_fixture;};
struct View;
View* create(lv_obj_t* parent,unsigned screen,Config cfg);
lv_obj_t* root(View*);
lv_obj_t* node(View*,unsigned index);
unsigned find_screen(const char* id);
bool set_text(View*,const char* slot,const char* utf8);
bool set_text_index(View*,unsigned index,const char* utf8);
bool set_width(View*,unsigned index,int width);
unsigned decoded_bytes(const View*);
unsigned failed_assets(const View*);
bool is_fixture(const View*);
void destroy(View*);
}
