#pragma once
#include <stdint.h>
#include "rio_board_r33_map.h"

// Candidate R33 paired harness, not a released or identified BSP.
namespace rio_wake_candidate {
constexpr int crown_a=rio_r33::enc_a, crown_b=rio_r33::enc_b, crown_push=rio_r33::crown_push, plus=rio_r33::plus_key, minus=rio_r33::minus_key;
constexpr uint64_t pin(int n){return UINT64_C(1)<<n;}
constexpr uint64_t deep_keys=pin(crown_push);
constexpr uint64_t light_keys=deep_keys|pin(plus)|pin(minus);
constexpr bool key_mask_allowed(bool deep,bool active_low,uint64_t mask){
 return active_low&&mask!=0&&(mask&~(deep?deep_keys:light_keys))==0;
}
}
