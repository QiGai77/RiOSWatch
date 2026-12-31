#pragma once
#include "rio_connect_frame.h"
#include <stdint.h>

namespace rio_connect {
// Fixed-size persistent journal, including tombstones. Capacity exhaustion
// rejects rather than evicting tombstones and resurrecting deleted content.
struct Item {
 char id[33]{},title[65]{},lines[3][101]{};
 uint32_t version=0; int64_t utc=0;
 uint8_t position=0,count=0,kind=0; bool deleted=false,shown=false;
};
enum class StoreResult { Accepted, Replay, Conflict, Stale, Full, Error };
struct Experiment {
 char id[33]{};
 uint32_t version=0;
 uint8_t pending=0;
 bool received=false;
};
struct Store {
 uint32_t magic=0x52434e32;
 Item items[12]{};
 Experiment experiments[8]{};
 uint8_t active_experiment=0;
 Experiment* find_experiment(const char* id){if(!id_valid(id))return nullptr;for(auto& x:experiments)if(!strcmp(x.id,id))return &x;return nullptr;}
 Experiment* active(){return active_experiment<8&&experiments[active_experiment].id[0]?&experiments[active_experiment]:nullptr;}
 Experiment* allocate_experiment(){for(unsigned i=0;i<8;++i)if(!experiments[i].id[0]){active_experiment=i;return &experiments[i];}return nullptr;}
 using Save=bool(*)(const Store&);
 static bool equal(const Item& a,const Item& b){
  if(a.kind!=b.kind||a.version!=b.version||a.deleted!=b.deleted)return false;
  if(a.deleted)return true;
  if(a.utc!=b.utc||a.position!=b.position||a.count!=b.count||strcmp(a.title,b.title))return false;
  for(unsigned i=0;i<a.count;++i)if(strcmp(a.lines[i],b.lines[i]))return false;
  return true;
 }
 StoreResult apply(const Item& value,Save save){
  Item* chosen=nullptr;
  for(auto& x:items){
   if(x.version&&x.kind==value.kind&&!strcmp(x.id,value.id)){chosen=&x;break;}
   if(!x.version&&!chosen)chosen=&x;
  }
  if(!chosen)return StoreResult::Full;
  if(chosen->version>value.version)return StoreResult::Stale;
  if(chosen->version==value.version)return equal(*chosen,value)?StoreResult::Replay:StoreResult::Conflict;
  Item before=*chosen;*chosen=value;
  if(!save||!save(*this)){*chosen=before;return StoreResult::Error;}
  return StoreResult::Accepted;
 }
 bool visible(const Item& item,int64_t utc)const{
  return item.version&&!item.deleted&&(item.kind!=1||!item.utc||(utc>0&&item.utc>utc));
 }
};
}
