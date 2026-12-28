#include "rio_board_ws143c_map.h"
#include "rio_ws143c_power.h"
#include <cassert>
#include <cstdio>
#include <vector>

static_assert(rio_ws143c::flashable, "1.43C target must be flashable");
static_assert(rio_ws143c::flash_bytes == 8u * 1024u * 1024u, "8 MiB flash expected");
static_assert(rio_ws143c::lcd_width == 466 && rio_ws143c::lcd_height == 466, "466x466 CO5300");
static_assert(rio_ws143c::lcd_col_offset == 8, "CO5300 circular panel col offset");
static_assert(rio_ws143c::i2c_sda == 47 && rio_ws143c::i2c_scl == 48, "I2C pins");
static_assert(rio_ws143c::touch_address == 0x15, "CST820 I2C address");
static_assert(rio_ws143c::codec_dac_address == 0x18 && rio_ws143c::codec_adc_address == 0x40, "Audio I2C");
static_assert(rio_ws143c_wake::key_mask_allowed(true, true, rio_ws143c_wake::pin(0)), "BOOT deep wake");
static_assert(rio_ws143c_wake::key_mask_allowed(true, true, rio_ws143c_wake::pin(17)), "TP_INT deep wake");
static_assert(!rio_ws143c_wake::key_mask_allowed(true, true, rio_ws143c_wake::pin(38)), "Non-RTC pin blocked");

int main() {
 std::vector<RioInputEvent> events;
 auto emit = [](void* ctx, RioInputEvent ev) -> bool {
  static_cast<std::vector<RioInputEvent>*>(ctx)->push_back(ev);
  return true;
 };

 RioWs143cButton btn{};
 rio_ws143c_button_init(&btn, 20, 450, 320);

 // 1. Boot with button held: must NOT fire click or PTT
 rio_ws143c_button_poll(&btn, true, 0, emit, &events);
 rio_ws143c_button_poll(&btn, true, 600, emit, &events);
 rio_ws143c_button_poll(&btn, false, 630, emit, &events);
 rio_ws143c_button_poll(&btn, false, 1000, emit, &events);
 assert(events.empty());

 // 2. Short single click -> Wake + CrownClick (after double-click window expires)
 rio_ws143c_button_poll(&btn, true, 1100, emit, &events);
 rio_ws143c_button_poll(&btn, true, 1125, emit, &events);
 rio_ws143c_button_poll(&btn, false, 1180, emit, &events);
 rio_ws143c_button_poll(&btn, false, 1205, emit, &events);
 rio_ws143c_button_poll(&btn, false, 1550, emit, &events);
 assert(events.size() == 2);
 assert(events[0].kind == RioInputKind::Wake);
 assert(events[1].kind == RioInputKind::CrownClick);
 events.clear();

 // 3. Double click -> Wake, Wake, Minus
 rio_ws143c_button_poll(&btn, true, 2000, emit, &events);
 rio_ws143c_button_poll(&btn, true, 2025, emit, &events);
 rio_ws143c_button_poll(&btn, false, 2060, emit, &events);
 rio_ws143c_button_poll(&btn, false, 2085, emit, &events);
 rio_ws143c_button_poll(&btn, true, 2150, emit, &events);
 rio_ws143c_button_poll(&btn, true, 2175, emit, &events);
 rio_ws143c_button_poll(&btn, false, 2210, emit, &events);
 rio_ws143c_button_poll(&btn, false, 2235, emit, &events);
 assert(events.size() == 3);
 assert(events[0].kind == RioInputKind::Wake);
 assert(events[1].kind == RioInputKind::Wake);
 assert(events[2].kind == RioInputKind::Minus);
 events.clear();

 // 4. Long hold >= 450ms -> Wake, Ptt(1), release -> Ptt(0)
 rio_ws143c_button_poll(&btn, true, 3000, emit, &events);
 rio_ws143c_button_poll(&btn, true, 3025, emit, &events);
 rio_ws143c_button_poll(&btn, true, 3480, emit, &events);
 assert(events.size() == 2);
 assert(events[0].kind == RioInputKind::Wake);
 assert(events[1].kind == RioInputKind::Ptt && events[1].value == 1);
 rio_ws143c_button_poll(&btn, false, 3600, emit, &events);
 rio_ws143c_button_poll(&btn, false, 3625, emit, &events);
 assert(events.size() == 3);
 assert(events[2].kind == RioInputKind::Ptt && events[2].value == 0);

 std::puts("PASS ws143c_board_host: 1.43C pin contract + BOOT single/double/hold state machine");
 return 0;
}
