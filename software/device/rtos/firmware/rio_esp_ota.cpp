#include "rio_esp_ota.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <esp_ota_ops.h>
#include <esp_app_desc.h>
#include <mbedtls/pk.h>
#include <mbedtls/ecp.h>
#include <mbedtls/sha256.h>
#include <atomic>
#include <cstring>
#include <cstdio>
namespace {
std::atomic<bool> busy{false};constexpr uint32_t DEADLINE_MS=300000;
struct Guard{~Guard(){busy=false;}};
bool bounded(const char* s,size_t n){return s&&strnlen(s,n+1)<=n&&*s;}
bool origin_ok(const char* u){
 if(!bounded(u,159)||strncmp(u,"https://",8))return false;const char* p=u+8,*first=p;
 while(*p&&*p!=':'){unsigned char c=*p++;if((c<'a'||c>'z')&&(c<'A'||c>'Z')&&(c<'0'||c>'9')&&c!='.'&&c!='-')return false;}
 if(p==first||*first=='.'||*first=='-'||p[-1]=='.'||p[-1]=='-')return false;
 if(*p==':'){unsigned n=0;const char* start=++p;while(*p){if(*p<'0'||*p>'9'||n>6553)return false;n=n*10+*p++-'0';}if(p==start||!n||n>65535)return false;}return !*p;
}
bool verify(void* ctx,const uint8_t* bytes,size_t n,const uint8_t* sig,size_t sn){
 const auto* key=(const char*)ctx;if(!bounded(key,1024)||!strstr(key,"-----BEGIN PUBLIC KEY-----")||!strstr(key,"-----END PUBLIC KEY-----"))return false;
 mbedtls_pk_context pk;mbedtls_pk_init(&pk);uint8_t digest[32]{};bool ok=mbedtls_sha256(bytes,n,digest,0)==0&&mbedtls_pk_parse_public_key(&pk,(const uint8_t*)key,strlen(key)+1)==0;
 if(ok){auto type=mbedtls_pk_get_type(&pk);ok=(type==MBEDTLS_PK_ECKEY||type==MBEDTLS_PK_ECDSA)&&mbedtls_pk_can_do(&pk,MBEDTLS_PK_ECDSA);
 if(ok){auto* e=mbedtls_pk_ec(pk);ok=e&&mbedtls_ecp_keypair_get_group_id(e)==MBEDTLS_ECP_DP_SECP256R1;}if(ok)ok=mbedtls_pk_verify(&pk,MBEDTLS_MD_SHA256,digest,sizeof digest,sig,sn)==0;}
 mbedtls_pk_free(&pk);return ok;
}
bool version_matches(const char* v,uint32_t build){if(!v||!build)return false;char e[24];snprintf(e,sizeof e,"rio-%lu",(unsigned long)build);return !strncmp(v,e,32);}
bool ready(const RioEspOtaConfig& c){return c.trusted_clock&&c.service_quiescent&&c.battery&&c.trusted_clock(c.ctx)&&c.service_quiescent(c.ctx)&&WiFi.status()==WL_CONNECTED;}
bool can_continue(const RioEspOtaConfig& c,uint32_t t,bool before_erase=false){
 if(millis()-t>DEADLINE_MS||(c.cancelled&&c.cancelled(c.ctx))||!c.service_quiescent(c.ctx)||!c.trusted_clock(c.ctx))return false;
 uint8_t pct=0;const bool valid=c.battery(c.ctx,&pct);
 return rio_ota_power_ready(valid,pct,before_erase);
}
class Sink:public Stream{
 esp_ota_handle_t handle;const RioEspOtaConfig& c;uint32_t started;size_t total;mbedtls_sha256_context sha;
 public:size_t used=0;bool failed=false,flash_failed=false,aborted=false,hash_ok=false;
 Sink(esp_ota_handle_t h,const RioEspOtaConfig& cfg,size_t n,uint32_t t):handle(h),c(cfg),started(t),total(n){mbedtls_sha256_init(&sha);hash_ok=mbedtls_sha256_starts(&sha,0)==0;}
 ~Sink(){mbedtls_sha256_free(&sha);}
 size_t write(uint8_t b)override{return write(&b,1);}
 size_t write(const uint8_t* p,size_t n)override{
 if(!can_continue(c,started)){aborted=failed=true;return 0;}
 if(failed||!hash_ok||!p||n>total-used){failed=true;return 0;}
 if(esp_ota_write(handle,p,n)!=ESP_OK){flash_failed=failed=true;return 0;}
 if(mbedtls_sha256_update(&sha,p,n)!=0){failed=true;return 0;}used+=n;if(c.progress)c.progress(c.ctx,used,total);return n;}
 bool verify_hash(const uint8_t e[32]){uint8_t a[32]{};return hash_ok&&!failed&&used==total&&mbedtls_sha256_finish(&sha,a)==0&&rio_ota_digest_equal(a,e);}
 int available()override{return 0;}int read()override{return -1;}int peek()override{return -1;}void flush()override{}
};
struct FinalizeContext{
 const RioEspOtaConfig& cfg;uint32_t started;esp_ota_handle_t handle;
 const esp_partition_t* next;const esp_app_desc_t* own;const RioOtaManifest& manifest;
};
bool final_continue(void* p){auto& f=*static_cast<FinalizeContext*>(p);return can_continue(f.cfg,f.started);}
void final_abort(void* p){auto& f=*static_cast<FinalizeContext*>(p);esp_ota_abort(f.handle);}
bool final_seal(void* p){auto& f=*static_cast<FinalizeContext*>(p);return esp_ota_end(f.handle)==ESP_OK;}
bool final_match(void* p){
 auto& f=*static_cast<FinalizeContext*>(p);esp_app_desc_t desc{};
 return esp_ota_get_partition_description(f.next,&desc)==ESP_OK&&
  version_matches(desc.version,f.manifest.build)&&desc.secure_version==f.manifest.secure_version&&
  !strncmp(desc.project_name,f.own->project_name,sizeof desc.project_name);
}
bool final_select(void* p){auto& f=*static_cast<FinalizeContext*>(p);return esp_ota_set_boot_partition(f.next)==ESP_OK;}
}
RioOtaResult rio_esp_ota_install(const RioEspOtaConfig& cfg,bool confirm,const uint8_t* m,size_t n,const uint8_t* sig,size_t sn){
 if(!confirm)return RioOtaResult::NotAuthorized;
 if(!origin_ok(cfg.https_origin)||!bounded(cfg.ca_pem,8192)||!strstr(cfg.ca_pem,"-----BEGIN CERTIFICATE-----")||!ready(cfg))return RioOtaResult::Unsupported;
 bool e=false;if(!busy.compare_exchange_strong(e,true))return RioOtaResult::Busy;Guard guard;
 uint8_t batt=0;bool bv=cfg.battery(cfg.ctx,&batt);const auto* own=esp_app_get_description();const auto* running=esp_ota_get_running_partition();const auto* next=esp_ota_get_next_update_partition(nullptr);
 if(!own||!running||!next||next->address==running->address||next->subtype<ESP_PARTITION_SUBTYPE_APP_OTA_0||next->subtype>ESP_PARTITION_SUBTYPE_APP_OTA_15||!version_matches(own->version,cfg.installed_build)||rio_esp_ota_pending_verify())return RioOtaResult::Unsupported;
 RioOtaPolicy policy{cfg.board,cfg.installed_build,own->secure_version,next->size};RioOtaManifest x{};
 auto result=rio_ota_accept(m,n,sig,sn,policy,verify,(void*)cfg.manufacturer_pubkey_pem,confirm,bv,batt,x);if(result!=RioOtaResult::Ready)return result;
 char path[100];if(!rio_ota_release_path(x,path,sizeof path))return RioOtaResult::InvalidManifest;
 uint32_t start=millis();if(!can_continue(cfg,start,true))return RioOtaResult::Cancelled;
 WiFiClientSecure tls;tls.setCACert(cfg.ca_pem);tls.setHandshakeTimeout(7);
 HTTPClient h;h.setConnectTimeout(7000);h.setTimeout(7000);h.setReuse(false);h.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
 const char* headers[]={"Content-Type"};h.collectHeaders(headers,1);if(!h.begin(tls,String(cfg.https_origin)+path))return RioOtaResult::TransportError;
 int status=h.GET(),len=h.getSize();if(status!=200||len!=(int)x.image_bytes||h.header("Content-Type")!="application/octet-stream"){h.end();return RioOtaResult::TransportError;}
 if(!can_continue(cfg,start,true)){h.end();return RioOtaResult::Cancelled;}esp_ota_handle_t handle=0;if(esp_ota_begin(next,x.image_bytes,&handle)!=ESP_OK){h.end();return RioOtaResult::FlashError;}
 Sink sink(handle,cfg,x.image_bytes,start);int got=h.writeToStream(&sink);h.end();
 // Keep the stream failure reason stable. The shared commit boundary
 // also rechecks power, clock and quiescence before sealing/boot selection.
 auto streamed=sink.aborted||!can_continue(cfg,start)?RioOtaResult::Cancelled:
  sink.flash_failed?RioOtaResult::FlashError:
  got==len&&sink.verify_hash(x.image_sha256)?RioOtaResult::Ready:RioOtaResult::ImageMismatch;
 FinalizeContext f{cfg,start,handle,next,own,x};
 return rio_ota_finalize(streamed,{&f,final_continue,final_abort,final_seal,final_match,final_select});
}
bool rio_esp_ota_pending_verify(){esp_ota_img_states_t s;const auto* p=esp_ota_get_running_partition();return p&&esp_ota_get_state_partition(p,&s)==ESP_OK&&s==ESP_OTA_IMG_PENDING_VERIFY;}
RioOtaResult rio_esp_ota_boot_health(bool confirm,const RioOtaSelfTest& t){
 return rio_ota_confirm_boot(rio_esp_ota_pending_verify(),confirm,t,
   [](void*){return esp_ota_mark_app_valid_cancel_rollback()==ESP_OK;},nullptr);
}
RioOtaResult rio_esp_ota_rollback(bool confirm){
 if(!confirm)return RioOtaResult::NotAuthorized;
 const bool pending=rio_esp_ota_pending_verify();
 return rio_ota_revert_boot(pending,pending&&esp_ota_check_rollback_is_possible(),confirm,
   [](void*){return esp_ota_mark_app_invalid_rollback_and_reboot()==ESP_OK;},nullptr);
}
#ifdef CONFIG_APP_ROLLBACK_ENABLE
// Override the Arduino core's weak immediate verification hook.
extern "C" bool verifyRollbackLater(){return true;}
#endif
