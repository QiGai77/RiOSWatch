#pragma once
#include <cstdint>
#include <cstddef>
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef uint32_t TickType_t;
constexpr BaseType_t pdPASS=1,pdFAIL=0;
constexpr uint32_t portTICK_PERIOD_MS=1;
#define pdMS_TO_TICKS(x) ((TickType_t)(x))
