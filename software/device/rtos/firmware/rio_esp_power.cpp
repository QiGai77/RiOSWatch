#include "rio_esp_power.h"
#include "rio_rtos_runtime.h"
#include "rio_esp_ota.h"
#include <Arduino.h>
#include <WiFi.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
namespace {
bool mask_safe(uint64_t m){
 for(int i=0;i<64;i++)if(m&(1ull<<i)){
  if(i>21||i==0||i==3||i==19||i==20||!GPIO_IS_VALID_GPIO(i)||!esp_sleep_is_valid_wakeup_gpio((gpio_num_t)i))return false;
 }
 return true;
}
bool released(uint64_t mask){
 for(int i=0;i<64;i++)if(mask&(1ull<<i))if(!GPIO_IS_VALID_GPIO(i)||gpio_get_level((gpio_num_t)i)!=1)return false;
 return true;
}
void disable_digital(uint64_t mask){
 for(int i=0;i<64;i++)if(mask&(1ull<<i))gpio_wakeup_disable((gpio_num_t)i);
}
}
bool rio_esp_sleep(bool confirm,bool deep,const RioEspSleepConfig& c){
 if(!c.peripherals_quiescent||!c.network_disconnected||!c.alarm_wake_checked||(!c.wake_gpio_mask&&!c.timer_us))return false;
 const bool digital=c.candidate_harness&&!deep;
 if(c.candidate_harness){
  if(!rio_wake_candidate::key_mask_allowed(deep,c.active_low,c.wake_gpio_mask)||
     !c.candidate_wake_qualified||(!deep&&!c.resume_after_light_sleep))return false;
#if defined(CONFIG_PM_POWER_DOWN_PERIPHERAL_IN_LIGHT_SLEEP) && CONFIG_PM_POWER_DOWN_PERIPHERAL_IN_LIGHT_SLEEP
  if(digital)return false;
#endif
 }
 if(!digital&&!mask_safe(c.wake_gpio_mask))return false;
 const auto s=rio_rtos_stats();
 RioSleepGate g{confirm,s.shutting_down&&s.drained,c.peripherals_quiescent(c.ctx),c.network_disconnected(c.ctx)&&WiFi.status()!=WL_CONNECTED,c.alarm_wake_checked(c.ctx),rio_esp_ota_pending_verify(),c.timer_us};
 if(!rio_power_sleep_allowed(g))return false;
 if(c.candidate_harness&&(!c.candidate_wake_qualified(c.ctx)||!released(c.wake_gpio_mask)))return false;
 uint64_t enabled=0; bool gpio=false,timer=false;
 auto cleanup=[&](){
  if(digital){if(gpio)esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);disable_digital(enabled);}
  else if(gpio)esp_sleep_disable_ext1_wakeup_io(c.wake_gpio_mask);
  if(timer)esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
 };
 if(c.wake_gpio_mask){
  if(digital){
   for(int i=0;i<64;i++)if(c.wake_gpio_mask&(1ull<<i)){
    if(!GPIO_IS_VALID_GPIO(i)||gpio_wakeup_enable((gpio_num_t)i,GPIO_INTR_LOW_LEVEL)!=ESP_OK){cleanup();return false;}
    enabled|=(1ull<<i);
   }
   if(esp_sleep_enable_gpio_wakeup()!=ESP_OK){cleanup();return false;}
  }else if(esp_sleep_enable_ext1_wakeup_io(c.wake_gpio_mask,c.active_low?ESP_EXT1_WAKEUP_ANY_LOW:ESP_EXT1_WAKEUP_ANY_HIGH)!=ESP_OK)return false;
  gpio=true;
 }
 if(c.timer_us){
  if(esp_sleep_enable_timer_wakeup(c.timer_us)!=ESP_OK){cleanup();return false;}
  timer=true;
 }
 if(c.candidate_harness&&!released(c.wake_gpio_mask)){cleanup();return false;}
 if(deep){esp_deep_sleep_start();} // does not return on ESP32
 esp_err_t e=esp_light_sleep_start();
 cleanup();
 if(e!=ESP_OK)return false;
 // Workers were drained, so a real BSP must perform a verified recovery
 // (e.g. orderly restart; do not re-init the singleton blindly).
 return !c.candidate_harness||c.resume_after_light_sleep(c.ctx);
}
uint32_t rio_esp_wake_cause(){return uint32_t(esp_sleep_get_wakeup_cause());}
