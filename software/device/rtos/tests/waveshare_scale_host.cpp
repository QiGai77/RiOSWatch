#include "../../boards/waveshare_146/bsp/rio_waveshare_scale.h"
#include <cassert>
#include <vector>
using namespace rio_ws146;
int main(){
 assert(edge(0)==0&&edge(logical)==physical);
 assert(!inside_panel(-1,206)&&!inside_panel(412,206));
 assert(!inside_panel(0,0)&&!inside_panel(411,411)&&inside_panel(206,206));
 assert(inside_panel(0,205)&&inside_panel(411,206)&&inside_panel(206,0)&&inside_panel(205,411));
 for(int y=0;y<physical;y++)for(int x=0;x<physical;x++){
  assert(inside_panel(x,y)==inside_panel(physical-1-x,y));
  assert(inside_panel(x,y)==inside_panel(x,physical-1-y));
 }
 assert(touch_coord(0)==0&&touch_coord(411)==465);
 for(int x=0;x<physical;++x)assert(edge(sample(x))<=x&&x<edge(sample(x)+1));
 std::vector<uint8_t> src(logical*logical*2),out(physical*physical*2);
 for(size_t i=0;i<src.size();++i)src[i]=uint8_t(i*13+i/97);
 assert(raster(0,0,465,465,src.data(),932,out.data(),out.size()));
 for(int y=0;y<physical;++y)for(int x=0;x<physical;++x){
  size_t a=(sample(y)*logical+sample(x))*2,b=(y*physical+x)*2;
  assert(out[b]==src[a+1]&&out[b+1]==src[a]);
 }
 for(int y=0;y<logical;y+=20){int end=y+20<logical?y+20:logical;std::vector<uint8_t> tile(physical*20*2);
  assert(raster(0,y,465,end-1,src.data()+y*932,932,tile.data(),tile.size()));
  for(int z=edge(y);z<edge(end);++z)for(int i=0;i<physical*2;++i)assert(tile[(z-edge(y))*physical*2+i]==out[z*physical*2+i]);
 }
 assert(!raster(0,0,465,465,src.data(),932,out.data(),1));
 // Exhaustive SPD2010 4-pixel X-axis alignment check over all logical pairs.
 for(int32_t x1=0;x1<logical;++x1){
  for(int32_t x2=x1;x2<logical;++x2){
   int32_t ax1=x1,ax2=x2;
   align_logical_x(ax1,ax2);
   assert(ax1>=0&&ax1<=x1&&ax2>=x2&&ax2<logical);
   assert((edge(ax1)&3)==0&&(edge(ax2+1)&3)==0);
  }
 }
 {
  int32_t ax1=5,ax2=19;
  align_logical_x(ax1,ax2);
  assert((edge(ax1)&3)==0&&(edge(ax2+1)&3)==0);
  std::vector<uint8_t> aligned_tile((edge(ax2+1)-edge(ax1))*20*2);
  assert(raster(ax1,0,ax2,19,src.data()+ax1*2,932,aligned_tile.data(),aligned_tile.size()));
 }
}
