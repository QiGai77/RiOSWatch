#pragma once
// Host platform only. Device port can supply the same LVGL display/indev/tick integration.
#include "rio_ui.h"
#include <cstdint>
#include <cstddef>
#include <string>
namespace rio_host {
using TickCallback=void(*)(uint32_t elapsed_ms);
bool init();
void shutdown();
void advance(uint32_t ms, TickCallback callback=nullptr);
void set_pointer(int x,int y,bool down);
void tap(int x,int y,TickCallback callback=nullptr);
void hold(int x,int y,uint32_t ms,TickCallback callback=nullptr);
void swipe(int x1,int y1,int x2,int y2,uint32_t ms,TickCallback callback=nullptr);
void refresh();
bool snapshot(const std::string& path,bool panel_pixels=false);
const uint16_t* framebuffer();
size_t framebuffer_pixels();
uint64_t flush_count();
uint64_t flushed_pixels();
uint32_t tick_ms();
}
