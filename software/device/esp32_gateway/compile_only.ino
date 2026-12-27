#include <Arduino.h>
#include "src/app/rio_device_port.h"
#include "src/app/rio_esp_gateway.h"
// Compile-only, empty credentials fail closed. Never upload this fixture.
volatile bool opt_in = false;
alignas(32) static uint8_t a[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
alignas(32) static uint8_t b[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
static bool flush(int32_t,int32_t,int32_t,int32_t,const uint8_t*,uint32_t,void*){return true;}
static bool touch(int32_t*x,int32_t*y,bool*p,void*){*x=*y=0;*p=false;return true;}
static uint32_t last=0;
void setup(){RioDeviceConfig c{};c.draw_a=a;c.draw_b=b;c.draw_bytes_each=sizeof(a);c.flush=flush;c.touch=touch;rio_device_init(&c);if(opt_in){RioEspGatewayConfig g{};rio_esp_gateway_start(g);}last=millis();}
void loop(){uint32_t now=millis();rio_device_poll(now-last);last=now;rio_esp_gateway_poll();if(opt_in)rio_esp_gateway_stop();delay(10);}
