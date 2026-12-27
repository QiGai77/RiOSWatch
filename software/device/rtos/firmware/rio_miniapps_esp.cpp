#include "rio_miniapps_esp.h"
#include "rio_miniapps.h"
#include <Preferences.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ecp.h>
#include <string.h>
namespace {
struct State {mbedtls_pk_context key;Preferences nvs;bool initialized=false;} state;
bool hash(void*,const uint8_t* p,size_t n,uint8_t out[32]){return mbedtls_sha256(p,n,out,0)==0;}
bool verify(void*,const uint8_t d[32],const uint8_t* sig,size_t n){return mbedtls_pk_verify(&state.key,MBEDTLS_MD_SHA256,d,32,sig,n)==0;}
bool load(void*,uint8_t* p,size_t cap,size_t* got){if(!state.nvs.isKey("registry")){*got=0;return true;}size_t n=state.nvs.getBytesLength("registry");if(!n||n>cap)return false;*got=state.nvs.getBytes("registry",p,n);return *got==n;}
bool save(void*,const uint8_t* p,size_t n){return state.nvs.putBytes("registry",p,n)==n;}
}
bool rio_miniapps_esp_configure(const char* pem){
 if(state.initialized||!pem||strnlen(pem,4096)>=4096)return false;mbedtls_pk_init(&state.key);
 if(mbedtls_pk_parse_public_key(&state.key,(const uint8_t*)pem,strlen(pem)+1)!=0||!mbedtls_pk_can_do(&state.key,MBEDTLS_PK_ECKEY)||mbedtls_pk_get_bitlen(&state.key)!=256){mbedtls_pk_free(&state.key);return false;}
 if(mbedtls_pk_ec(state.key)->MBEDTLS_PRIVATE(grp).id!=MBEDTLS_ECP_DP_SECP256R1){mbedtls_pk_free(&state.key);return false;}
 if(!state.nvs.begin("rio-mini",false)){mbedtls_pk_free(&state.key);return false;}
 RioMiniConfig cfg{nullptr,hash,verify,load,save};state.initialized=rio_miniapps_configure(cfg);
 if(!state.initialized){state.nvs.end();mbedtls_pk_free(&state.key);}return state.initialized;
}
bool rio_miniapps_esp_offer(const uint8_t* p,size_t n){return state.initialized&&rio_miniapps_offer(p,n);}
