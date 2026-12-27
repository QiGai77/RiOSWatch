#pragma once
#include <stddef.h>
#include <stdint.h>
bool rio_miniapps_esp_configure(const char* public_key_pem);
bool rio_miniapps_esp_offer(const uint8_t* package,size_t length);
