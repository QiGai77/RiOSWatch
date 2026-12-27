/* Compile-only fixture: no screen, touch bus, GPIO, audio, Wi-Fi or service init.
 * Never upload this fixture to a device; it is only a toolchain/link smoke. */
#include <Arduino.h>
#include "src/app/rio_device_port.h"

alignas(32) static uint8_t pixels_a[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
alignas(32) static uint8_t pixels_b[LV_DRAW_BUF_SIZE(RIO_W,RIO_DEVICE_DEFAULT_ROWS,LV_COLOR_FORMAT_RGB565)];
static volatile uint8_t observed_pixel;
static bool running=false;
static uint32_t last_ms=0;

static bool fake_flush(int32_t,int32_t,int32_t,int32_t,const uint8_t* pixels,uint32_t,void*){
    observed_pixel = pixels[0];   // consume one byte; no panel output
    return true;
}
static bool fake_touch(int32_t* x,int32_t* y,bool* pressed,void*){
    *x=0; *y=0; *pressed=false; return true;
}

void setup(){
    RioDeviceConfig config{};
    config.draw_a=pixels_a;
    config.draw_b=pixels_b;
    config.draw_bytes_each=sizeof(pixels_a);
    config.flush=fake_flush;
    config.touch=fake_touch;
    config.demo=false;
    running=rio_device_init(&config);
    last_ms=millis();
}

void loop(){
    uint32_t now=millis(),elapsed=now-last_ms;last_ms=now;
    if(running)rio_device_poll(elapsed);
    delay(10);
}
