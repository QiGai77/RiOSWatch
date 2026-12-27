#include "lvgl.h"
#pragma once
#include <stdint.h>

// Stored as bit 0 = light mode, upper bits = accent index.
namespace rio_theme {
inline uint8_t choice=0;
inline bool light(){return (choice&1)!=0;}
inline unsigned accent(){return choice>>1;}
constexpr uint32_t swatches[]={0xA8C7FA,0x8DE1C1,0xCDB5FF,0xFFAFCA,0xFFBE83,0x88E0F1};
constexpr uint32_t daytime[]={0x245AC2,0x006B52,0x7042C4,0xB12660,0xA5470D,0x00697C};
inline uint32_t primary(){return light()?daytime[accent()]:swatches[accent()];}
inline uint32_t rgb(uint32_t c){
 switch(c){
 case 0xADC6F9:case 0xA8C7FA:case 0xB1CCFF:case 0x90ABE3:return primary();
 case 0x112A4B:case 0x0B2036:case 0x102745:return light()?0xFFFFFF:c;
 case 0x171622:case 0x172737:return c; // Seed eyes and icon ink
 }
 if(!light())return c;
 switch(c){
 case 0:return 0xFFFFFF;
 case 0x1D2F2B:return 0xD4F3E7;
 case 0x29253B:return 0xEDE6FF;
 case 0xA8E9C8:case 0x9FE6B8:case 0x94E2BC:return 0x00664D;
 case 0xD8C9FF:return 0x593D91;
 case 0xF28B82:case 0xF59A9E:return 0xAB273D;
 case 0xF1CF97:case 0xFFD39C:case 0xFFD17D:return 0x874311;
 }
 unsigned r=c>>16,g=(c>>8)&255,b=c&255;
 unsigned l=(r*3+g*6+b)/10;
 if(l<36)return 0xF4F5F9;
 if(l<61)return 0xE9ECF3;
 if(l<90)return 0xD6DBE6;
 if(l<180)return 0x556079;
 if(l<215)return 0x384560;
 return 0x14192A;
}
inline lv_color_t color(uint32_t c){return lv_color_hex(rgb(c));}
}
