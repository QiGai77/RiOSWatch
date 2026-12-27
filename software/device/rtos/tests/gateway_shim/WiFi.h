#pragma once
#include <atomic>
constexpr int WL_CONNECTED=3,WIFI_STA=1;
struct FixtureWiFi {
 std::atomic<bool> linked{true};
 void persistent(bool){}void mode(int){}void begin(const char*,const char*){}void disconnect(bool,bool){}int status(){return linked.load()?WL_CONNECTED:0;}
};
inline FixtureWiFi WiFi;
