#pragma once
#include "rio_ui.h"
#include "rio_svg_native.h"
namespace rio_svg_bridge {
void configure(rio_svg_native::ReadAsset,void*);
unsigned select(const RioModel&);
bool enabled();
bool source(rio_svg_native::ReadAsset&,void*&);
struct Bridge;
Bridge* create(lv_obj_t*,unsigned,const RioModel&,RioCallbacks);
lv_obj_t* root(Bridge*);
unsigned index(const Bridge*);
bool held(const Bridge*);
void refresh(Bridge*,const RioModel&);
bool crown_turn(Bridge*,int);bool crown_click(Bridge*);
}
