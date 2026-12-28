#pragma once
#include "rio_ui.h"
#include "rio_svg_native.h"
namespace rio_svg_live_apps {
struct View;
unsigned screen(const RioModel&);
View* create(rio_svg_native::View*,unsigned,const RioModel&,RioCallbacks);
void refresh(View*,const RioModel&);
bool crown_turn(View*,int);
bool crown_click(View*);
}
