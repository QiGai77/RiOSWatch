#pragma once
#include <stdint.h>
#include <stddef.h>

// Shared, mutex-serialized I2C bus for Waveshare 1.43C (GPIO47 SDA / GPIO48 SCL).
// Used by CST820 touch (0x15), ES8311 DAC (0x18), and ES7210 ADC (0x40).
bool rio_ws143c_bus_init();
bool rio_ws143c_bus_ready();
bool rio_ws143c_i2c_write(uint8_t addr, const uint8_t* data, size_t len);
bool rio_ws143c_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
bool rio_ws143c_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t* out, size_t len);
