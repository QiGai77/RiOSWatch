#include <Arduino.h>
#include "src/app/rio_waveshare_146.h"
// Real Waveshare board boot path; CI compiles only, physical validation pending.
// Flashing is deliberately not performed by the build script.
void setup(){Serial.begin(115200);if(!rio_waveshare_start())Serial.println("RiOS BSP initialization failed");}
void loop(){rio_waveshare_poll();delay(5);}
