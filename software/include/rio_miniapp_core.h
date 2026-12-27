#pragma once
#include <stdint.h>
#include <stddef.h>
#define RIO_MINI_MAX 6
#define RIO_MINI_PACKAGE_MAX 512
#define RIO_MINI_DB_MAX 4096
enum class RioMiniKind:uint8_t {Counter=1,Card=2,Calculator=3};
struct RioMiniManifest {RioMiniKind kind;uint8_t permissions;uint32_t initial;char id[25],title[49],body[161];};
struct RioMiniRecord {RioMiniManifest manifest{};uint16_t package_bytes=0;uint32_t state=0;uint8_t package[RIO_MINI_PACKAGE_MAX]{};};
struct RioMiniConfig {
 void* ctx=nullptr;
 bool (*hash)(void*,const uint8_t*,size_t,uint8_t digest[32])=nullptr;
 bool (*verify)(void*,const uint8_t digest[32],const uint8_t* der,size_t)=nullptr;
 bool (*load)(void*,uint8_t*,size_t,size_t* read)=nullptr;
 bool (*save_atomic)(void*,const uint8_t*,size_t)=nullptr;
};
class RioMiniRegistry {
 RioMiniConfig cfg{};RioMiniRecord rows[RIO_MINI_MAX]{};RioMiniRecord offered{};
 uint8_t count_=0;bool ready_=false,has_offer_=false;
 bool decode(const uint8_t*,size_t,RioMiniRecord&) const;
 bool commit(const RioMiniRecord*,uint8_t);
public:
 bool configure(const RioMiniConfig&);void reset();
 bool ready()const{return ready_;}
 uint8_t count()const{return count_;}
 const RioMiniRecord* at(uint8_t i)const{return i<count_?&rows[i]:nullptr;}
 const RioMiniRecord* offer()const{return has_offer_?&offered:nullptr;}
 bool stage(const uint8_t*,size_t);void reject(){has_offer_=false;offered={};}
 bool install();bool remove(uint8_t);bool set_counter(uint8_t,uint32_t);
};
