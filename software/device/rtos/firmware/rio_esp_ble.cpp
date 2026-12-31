#include "rio_esp_ble.h"
#include "rio_connect_ble.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_random.h>
#include <network_provisioning/manager.h>
#include <network_provisioning/scheme_ble.h>
#include <atomic>
#include <cstring>
namespace {
constexpr uint32_t WINDOW_MS=120000;
std::atomic<bool> ended{false},success{false},failed{false};
bool manager=false,stop_requested=false,cancelled=false,timed_out=false;
RioBleState state=RioBleState::Idle;
uint32_t started=0;
RioBleDisplay display=nullptr;void* display_ctx=nullptr;
char pop[33]{},name[24]{};
void wipe(void* p,size_t n){auto* q=(volatile uint8_t*)p;while(n--)*q++=0;}
void event(void*,network_prov_cb_event_t event,void*){
 if(event==NETWORK_PROV_WIFI_CRED_SUCCESS)success=true;
 else if(event==NETWORK_PROV_WIFI_CRED_FAIL)failed=true;
 else if(event==NETWORK_PROV_END)ended=true;
}
void clear(){if(display)display(display_ctx,nullptr,nullptr);display=nullptr;display_ctx=nullptr;wipe(pop,sizeof pop);wipe(name,sizeof name);}
void request_stop(){if(manager&&!stop_requested){stop_requested=true;state=RioBleState::Stopping;network_prov_mgr_stop_provisioning();}}
}
bool rio_esp_ble_begin(bool physical_confirm,RioBleDisplay show,void* ctx){
 if(rio_connect_ble_active()||!physical_confirm||!show||manager||state==RioBleState::Active||state==RioBleState::Stopping||WiFi.status()==WL_CONNECTED)return false;
 ended=false;success=false;failed=false;stop_requested=false;cancelled=false;timed_out=false;
 // IDF provisioning manager Wi-Fi initialization; no app-level logging of POP.
 if(!WiFi.STA.begin(false)){state=RioBleState::Failed;return false;}
 network_prov_mgr_config_t c{};c.scheme=network_prov_scheme_ble;
 network_prov_event_handler_t none=NETWORK_PROV_EVENT_HANDLER_NONE;
 c.scheme_event_handler=none;c.app_event_handler={event,nullptr};
 if(network_prov_mgr_init(c)!=ESP_OK){state=RioBleState::Failed;return false;}manager=true;
 bool configured=false;
 if(network_prov_mgr_is_wifi_provisioned(&configured)!=ESP_OK||configured){
  network_prov_mgr_deinit();manager=false;state=configured?RioBleState::AlreadyConfigured:RioBleState::Failed;return false;
 }
 // 128-bit one-time hardware RNG, not a default PIN, nothing sent to cloud.
 uint8_t random[20];esp_fill_random(random,sizeof random);
 static const char h[]="0123456789abcdef";
 for(unsigned i=0;i<16;i++){pop[i*2]=h[random[i]>>4];pop[i*2+1]=h[random[i]&15];}
 snprintf(name,sizeof name,"RiOS-%02X%02X%02X%02X",random[16],random[17],random[18],random[19]);wipe(random,sizeof random);
 if(network_prov_mgr_start_provisioning(NETWORK_PROV_SECURITY_1,pop,name,nullptr)!=ESP_OK){
  network_prov_mgr_deinit();manager=false;clear();state=RioBleState::Failed;return false;
 }
 display=show;display_ctx=ctx;state=RioBleState::Active;started=millis();display(display_ctx,name,pop);return true;
}
RioBleState rio_esp_ble_poll(){
 if(!manager)return state;
 if(!success.load()&&millis()-started>=WINDOW_MS){timed_out=true;request_stop();}
 if(failed.load())request_stop(); // one failed credential attempt closes the window
 if(ended.load()){
  network_prov_mgr_deinit();manager=false;
  bool ok=success.load()&&!cancelled&&!timed_out&&WiFi.status()==WL_CONNECTED;
  if(!ok){
   // This session began only with empty credentials; discard unsuccessful data.
   // Explicitly stop station attempts, RAM+flash provisioning values removed.
   WiFi.disconnect(false,true);
  }
  clear();state=ok?RioBleState::Connected:timed_out?RioBleState::Expired:RioBleState::Failed;
 }
 return state;
}
void rio_esp_ble_cancel(){if(manager){cancelled=true;request_stop();}}
bool rio_esp_ble_take_wifi(char (&ssid)[33],char (&password)[65]){
 wipe(ssid,sizeof ssid);wipe(password,sizeof password);
 if(state!=RioBleState::Connected||manager||WiFi.status()!=WL_CONNECTED)return false;
 wifi_config_t c{};if(esp_wifi_get_config(WIFI_IF_STA,&c)!=ESP_OK)return false;
 size_t ns=strnlen((const char*)c.sta.ssid,32),np=strnlen((const char*)c.sta.password,64);
 bool ok=ns>0;
 if(ok){memcpy(ssid,c.sta.ssid,ns);memcpy(password,c.sta.password,np);}
 wipe(&c,sizeof c);return ok;
}
