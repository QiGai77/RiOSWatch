# R30: optional power expander BSP

Base checked: 18346fb2f6884bd4309bd315b744e9fc1ace70d7. This is an explicit R30-only integration, not automatic board detection or an admission to fabricate. The only I²C address is the TCA9537 fixed 7-bit address 0x49; 0x00 input, 0x01 output latch, 0x02 polarity, 0x03 direction. See [TI TCA9537](https://www.ti.com/lit/ds/symlink/tca9537.pdf) and board Power-R29.md.

The board must externally qualify R30/GNSS and R32/amp population, safe logic at actual controlled device, 3.3V bus, correct NTC, current budget, boot pin levels and reset. Keep read-only integration and both population flags false until then. No physical device tests were performed for this patch.

The board layer may use the provided Arduino-ESP32 3.3.11 `RioR30WireContext` adapter or supply an equivalent synchronous bounded I²C transaction callback (register pointer write followed by repeated START for reads; exactly one register write for writes). The callback must serialize on the same bus ownership mechanism as RTC, IMU and display touch; use the existing bus at 100 kHz, never reset or probe another device. Do not invoke it from ISR or LVGL callbacks. No general-call or full bus scanning. Only one live RioR30Power object may own this expander; mutex covers each multi-transaction operation and shadow.

```cpp
#include "rio_r30_wire.h"
// Owner initializes existing TwoWire at reviewed pins/100kHz and sets finite
// timeout (e.g. 40ms) independently. bus_ready is that successful outcome.
// shared_mutex is the existing non-recursive FreeRTOS bus mutex; every
// driver must take it over each complete transfer, including RX drain.
// Context, bus, mutex and power outlive audio/GNSS workers.
RioR30WireContext bus{&existingWire,shared_mutex,pdMS_TO_TICKS(20),50,bus_ready};
RioR30Power power(bus.backend(), {false, false});
if (!power.initialize()) {
    // Fail closed; do not register enabled audio/GNSS sources.
    // Report expander state unknown, request physical reset / inspection.
}
// Only after board-specific population and qualification, explicitly
// construct with respective true flags. The example does not enable either.
RioEspI2sConfig audio{}; // set six reviewed pins plus measured mic alignment
audio.amp_enable_checked = RioR30Power::amp_callback;
audio.amp_ctx = &power;   // leave legacy amp_enable null
RioEspGnssConfig gps{2,44,9600,RioR30Power::gnss_callback,&power};
```

Initialization reads response, clears output latch to 0xF0 and verifies, clears polarity inversion in low nibble, sets direction 0xF2. Verifies all control registers and physical logic input bits. P1 starts input and is externally pulled high to assert receiver sleep. Run solely via P1 output low. P0 output high only for a qualified speaker. Never drive P1 high. P2/P3 output low. Reserved upper nibble written as ones, readback checks low nibble.

BSP audio start uses the checked control to confirm off before I²S setup, then confirm on before playback samples, allows a settling delay and aborts/cleans up on failure. Legacy explicit board callbacks are retained for other boards, but they cannot claim verified off. No callback means playback refuses. GNSS uses checked start before UART, configures RX without pulls, attempts sleep on startup failure/end. Existing outward worker callback signatures remain compatible. ESP logs controlled-device stop failures; the board should expose direct `power.amplifier_state()` and `power.gnss_state()` to a hardware-fault/status screen rather than equating UI playback ended/GPS inactive with electrical off. Status confirms current expander pin logic only, not actual amp or GNSS current. The optional convenience BSP getters indicate last checked stop response only.

On NACK, timeout, inconsistent register/pin readback or unexpected POR, the controller latches Unknown and refuses further starts and ordinary stop commands. Best-effort safe writes are not a confirmed stop; UI/service must surface the fault. Explicit `shutdown()` or `initialize()` attempts a safe re-init and returns confirmation only after full verification. Invoke shutdown before deep sleep/normal power transition, require success and any independent peripheral quiescence checks; if bus is stuck or verification fails, do not claim sleep succeeded. Hardware may retain last outputs with ESP software restart or broken I²C. Recovery requires verified re-init or physical CHIP_EN reset / power removal. No sensor/ADC, UI or fabricated-device evidence is invented.

Host transaction-contract test from checkout root:
```sh
c++ -std=c++17 -Wall -Wextra -Werror -pedantic -pthread \
  -I device/rtos/firmware tests/r30_power_smoke.cpp -o /tmp/r30-power-smoke
/tmp/r30-power-smoke
```
The test verifies exact ordered writes, DNP/qualification gates, actual adapter callback values, simultaneous caller serialization, NACK/forced pin mismatch/POR/reset, failure during stop, recovery, and no output-high P1. It exercises a register-model fake, not the board, I²C electrical layer, or physical reset. Existing firmware target must be recompiled with ESP SDK once integrated; no SDK was installed in this host job.


## Arduino 3.3.11 adapter

`rio_r30_wire.cpp` is automatically staged and fingerprinted by `device/rtos/scripts/target_manifest.py` and is referenced by the non-flashable compile-only sketch. Its API usage was cross-checked against [Espressif Wire 3.3.11](https://github.com/espressif/arduino-esp32/blob/3.3.11/libraries/Wire/src/Wire.cpp). The owner, not the adapter, initializes the existing master bus, clock, timeout and mutex. No `begin()`, bus reset or change to timeout/clock is performed by this module. It refuses any address other than 0x49 and accepts only one-register reads/writes. The adapter uses finite external mutex acquisition, validates the existing Wire timeout (positive and not above owner cap, maximum 1000ms), and holds the mutex across pointer write, repeated START, read and drain. Core 3.3.11 defers the actual combined I²C transfer to `requestFrom`; the adapter requires exactly one received byte. Incomplete writes discard the buffered bytes and attempt STOP to release the core's internal lock, and incomplete reads flush received bytes without changing the caller's output.

**Preconditions:** only task context; all bus clients must obey the same mutex; never end/reconfigure Wire while context is live; the core's internal mutex can block indefinitely if a non-cooperative driver holds it or the bus lifetime is violated. The external timeout cannot override such misuse. No bus recovery is attempted after a fault; the R30 controller remains unknown pending safe reinitialization / board reset. The physical transfer cap is not a full multi-register procedure deadline.

Host test (also CTest `r30_wire_smoke`) compiles actual adapter source with explicit fake Wire/FreeRTOS headers:
```sh
c++ -std=c++17 -Wall -Wextra -Werror -pedantic -pthread \
  -I tests/fixtures/r30-wire -I device/rtos/firmware \
  tests/r30_wire_smoke.cpp device/rtos/firmware/rio_r30_wire.cpp -o /tmp/r30-wire-smoke
/tmp/r30-wire-smoke
```
The fixture demonstrates exact API call ordering, mutex contention, NACK/timeout/partial-length rejection, flushing and actual R30 controller integration. It is not proof of ESP SDK compilation or electrical behavior. Re-run the pinned target build and physical tests before using the population flags.
