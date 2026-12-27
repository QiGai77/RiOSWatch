#include "../firmware/rio_board_wake_candidate.h"
#include <cassert>
using namespace rio_wake_candidate;
static_assert(crown_a==38&&crown_b==5&&crown_push==4&&plus==39&&minus==40);
static_assert(key_mask_allowed(true,true,pin(4)));
static_assert(!key_mask_allowed(true,true,pin(39)));
static_assert(!key_mask_allowed(true,true,pin(40)));
static_assert(key_mask_allowed(false,true,pin(4)|pin(39)|pin(40)));
static_assert(!key_mask_allowed(false,false,pin(4)));
static_assert(!key_mask_allowed(false,true,pin(38)));
static_assert(!key_mask_allowed(false,true,pin(5)));
static_assert(!key_mask_allowed(false,true,pin(1)|pin(4)));
static_assert(!key_mask_allowed(false,true,pin(0)));
static_assert(!key_mask_allowed(true,true,pin(3)));
static_assert(!key_mask_allowed(false,true,pin(19)|pin(20)));
static_assert(!key_mask_allowed(false,true,0));
int main(){
 for(int i=0;i<64;++i){
  assert(key_mask_allowed(true,true,pin(i))==(i==4));
  assert(key_mask_allowed(false,true,pin(i))==(i==4||i==39||i==40));
 }
}
