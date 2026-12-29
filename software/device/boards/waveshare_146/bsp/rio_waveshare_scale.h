#pragma once
#include <stdint.h>
#include <stddef.h>
#include "rio_waveshare_146_map.h"
namespace rio_ws146 {
// Destination pixel p samples floor(p * logical / physical).
// Ceil endpoints partition the screen exactly, even for independent dirty rectangles.
constexpr int edge(int x) { return (x*physical+logical-1)/logical; }
constexpr int sample(int p) { return p*logical/physical; }
// The panel is physically circular, not the enclosing square. The exact
// same pixel-centre circle is used by firmware touch and by host rendering.
constexpr bool inside_panel(int x,int y){
 if(x<0||y<0||x>=physical||y>=physical)return false;
 int dx=2*x+1-physical,dy=2*y+1-physical;
 return dx*dx+dy*dy<=physical*physical;
}
constexpr int touch_coord(int p) { return (p*(logical-1)+(physical-1)/2)/(physical-1); }
inline bool raster(int x1,int y1,int x2,int y2,const uint8_t* src,size_t stride,uint8_t* out,size_t cap){
 if(!src||!out||x1<0||y1<0||x2>=logical||y2>=logical||x1>x2||y1>y2||stride<size_t(x2-x1+1)*2)return false;
 int left=edge(x1),right=edge(x2+1),top=edge(y1),bottom=edge(y2+1);
 if(size_t(right-left)*(bottom-top)*2>cap)return false;
 size_t pos=0;
 for(int y=top;y<bottom;++y)for(int x=left;x<right;++x){
  auto p=src+size_t(sample(y)-y1)*stride+2*(sample(x)-x1);
  // LVGL host-order RGB565 -> QSPI big-endian.
  out[pos++]=p[1];out[pos++]=p[0];
 }
 return true;
}
}
