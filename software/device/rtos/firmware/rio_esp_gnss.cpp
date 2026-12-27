#include "rio_esp_gnss.h"
#include <driver/uart.h>
#include <driver/gpio.h>
#include <esp_log.h>
#include <cstring>
#include <new>
class RioEspGnss{public:RioEspGnssConfig c{};bool active=false;bool sleep_confirmed=false;char line[128]{};size_t used=0;bool discard=false;rio_fitness::NmeaParser parser;};
namespace {
void sleep_receiver(RioEspGnss* g){
 g->sleep_confirmed=g->c.power(g->c.ctx,false);
 if(!g->sleep_confirmed)ESP_LOGE("RIO_POWER","GNSS sleep control not confirmed; verify hardware/reset");
}
bool pin_ok(int p){return p>=1&&p<=48&&p!=3&&p!=19&&p!=20&&p!=45&&p!=46&&!(p>=26&&p<=37)&&GPIO_IS_VALID_GPIO(p);}}
RioEspGnss* rio_esp_gnss_create(const RioEspGnssConfig& c){
 if((c.port!=1&&c.port!=2)||!pin_ok(c.rx_pin)||(c.baud!=4800&&c.baud!=9600&&c.baud!=38400&&c.baud!=115200)||!c.power)return nullptr;
 auto* g=new(std::nothrow) RioEspGnss;if(g)g->c=c;return g;
}
bool rio_esp_gnss_start(void* arg){auto* g=(RioEspGnss*)arg;if(!g||g->active)return false;auto p=(uart_port_t)g->c.port;
 if(uart_is_driver_installed(p))return false;
 g->sleep_confirmed=false;
 if(!g->c.power(g->c.ctx,true)){sleep_receiver(g);return false;}
 // RX only, no weak pulls; avoid feeding a disabled GNSS through its TX pin.
 if(gpio_set_pull_mode((gpio_num_t)g->c.rx_pin,GPIO_FLOATING)!=ESP_OK){sleep_receiver(g);return false;}
 uart_config_t u{};u.baud_rate=g->c.baud;u.data_bits=UART_DATA_8_BITS;u.parity=UART_PARITY_DISABLE;u.stop_bits=UART_STOP_BITS_1;u.flow_ctrl=UART_HW_FLOWCTRL_DISABLE;u.source_clk=UART_SCLK_DEFAULT;
 if(uart_param_config(p,&u)!=ESP_OK||uart_set_pin(p,UART_PIN_NO_CHANGE,g->c.rx_pin,UART_PIN_NO_CHANGE,UART_PIN_NO_CHANGE)!=ESP_OK||
 uart_driver_install(p,4096,0,0,nullptr,0)!=ESP_OK){sleep_receiver(g);return false;}
 uart_flush_input(p);g->used=0;g->discard=false;g->parser.reset();g->active=true;return true;
}
RioGpsPoll rio_esp_gnss_poll(void* arg,RioGpsFix* out){auto* g=(RioEspGnss*)arg;if(!g||!g->active||!out)return RioGpsPoll::Fault;uint8_t b[512];auto p=(uart_port_t)g->c.port;
 int n=uart_read_bytes(p,b,sizeof b,0);if(n<0)return RioGpsPoll::Fault;bool fix=false;
 for(int i=0;i<n;i++){char c=char(b[i]);if(c=='$'){g->used=0;g->discard=false;g->line[g->used++]=c;continue;}
 if(!g->used||g->discard)continue;if(c=='\n'){RioGpsFix a{};if(g->parser.feed(g->line,g->used,a)){*out=a;fix=true;}g->used=0;continue;}
 if(c=='\r')continue;if((uint8_t)c<32||(uint8_t)c>126||g->used>=sizeof g->line-1){g->discard=true;g->used=0;continue;}g->line[g->used++]=c;}
 return fix?RioGpsPoll::Fix:RioGpsPoll::NoNew;
}
void rio_esp_gnss_stop(void* arg){auto* g=(RioEspGnss*)arg;if(g){
 if(g->active)uart_driver_delete((uart_port_t)g->c.port);
 sleep_receiver(g);
 g->parser.reset();memset(g->line,0,sizeof g->line);g->used=0;g->active=false;
}}
bool rio_esp_gnss_sleep_confirmed(RioEspGnss* g){return g&&g->sleep_confirmed;}
void rio_esp_gnss_destroy(RioEspGnss* g){if(g){rio_esp_gnss_stop(g);delete g;}}
