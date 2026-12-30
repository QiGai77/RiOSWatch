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
// SPD2010 QSPI requires 4-pixel column alignment in physical 412px coordinates.
inline void align_logical_x(int32_t& x1, int32_t& x2){
 if(x1<0)x1=0; if(x2>=logical)x2=logical-1; if(x1>x2)return;
 const int l4=edge(x1)&~3;
 const int cand_l=sample(l4);
 if(cand_l<x1)x1=cand_l;
 int r4=(edge(x2+1)+3)&~3;
 if(r4>physical)r4=physical;
 const int cand_r=sample(r4)-1;
 if(cand_r>x2)x2=cand_r;
}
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
