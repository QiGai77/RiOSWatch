#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// Hardware-neutral, real input conditioning. Driver supplies measured contacts
// and acceleration, no PIN assignment or fake sensor values. Poll on BSP task.
enum class RioBoardEvent:uint8_t { CrownClick, CrownTurn, Plus, Minus, Ptt, Wake };
struct RioBoardInput { RioBoardEvent kind; int16_t value; };
struct RioRawInput {
 bool crown_down, plus_down, minus_down, encoder_a, encoder_b;
 bool motion_sample,motion_valid; float gx,gy,gz; // sample=true only on fresh read, false none
};
struct RioBoardInputConfig {
 uint16_t debounce_ms=25,crown_hold_ms=550;
 uint16_t wake_cooldown_ms=1500;
 uint8_t edges_per_detent=4;
 int8_t encoder_direction=1;
 bool shake_wake=true,raise_wake=true;
 // Axis points out of the display toward wearer in normal reading orientation.
 // Use measured calibration and disable raise wake until verified.
 uint8_t raise_axis=2; int8_t raise_sign=1;
};
using RioBoardEmit=bool(*)(void*,RioBoardInput);
struct RioBoardConditioner {
 RioBoardInputConfig config{};
 bool initialized=false;
 bool raw[3]{}, stable[3]{}, held=false, ptt_active=false, ptt_blocked=false;
 uint32_t changed[3]{},crown_at=0;
 uint8_t encoder=0; int accum=0;
 bool motion_initialized=false,raise_armed=false;
 uint8_t above_count=0; uint32_t last_motion=0,last_wake=0;
};
bool rio_board_conditioner_init(RioBoardConditioner*,const RioBoardInputConfig&);
void rio_board_conditioner_poll(RioBoardConditioner*,const RioRawInput&,uint32_t monotonic_ms,RioBoardEmit,void*);
void rio_board_conditioner_release(RioBoardConditioner*,RioBoardEmit,void*);

