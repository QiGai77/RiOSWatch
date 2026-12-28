#include "rio_ws143c_display.h"
#include "rio_board_ws143c_map.h"

#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_heap_caps.h>
#include <cstring>
#include <algorithm>

namespace {
spi_device_handle_t qspi_dev = nullptr;
SemaphoreHandle_t te_sem = nullptr;
bool display_inited = false;
bool dma_pending = false;
bool panel_awake = true;
uint8_t last_bright_hw = 0xD0;
spi_transaction_ext_t pending_tx{};
uint8_t* dma_scratch = nullptr;
constexpr size_t DMA_SCRATCH_BYTES = rio_ws143c::lcd_width * 48 * 2;
constexpr uint32_t MAX_TRANSFER_BYTES = rio_ws143c::lcd_width * 64 * 2 + 16;

void IRAM_ATTR te_isr(void*) {
 if (!te_sem) return;
 BaseType_t woken = pdFALSE;
 xSemaphoreGiveFromISR(te_sem, &woken);
 if (woken == pdTRUE) portYIELD_FROM_ISR();
}

bool qspi_cmd(uint8_t reg, const uint8_t* data, size_t len) {
 if (!qspi_dev) return false;
 spi_transaction_ext_t t{};
 t.base.flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;
 t.base.cmd = 0x02;
 t.base.addr = static_cast<uint64_t>(reg) << 8;
 t.base.length = len * 8;
 t.base.tx_buffer = data;
 t.command_bits = 8;
 t.address_bits = 24;
 return spi_device_polling_transmit(qspi_dev, &t.base) == ESP_OK;
}

bool qspi_cmd_u8(uint8_t reg, uint8_t val) { return qspi_cmd(reg, &val, 1); }

bool set_window(int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
 const uint16_t xs = static_cast<uint16_t>(x1 + rio_ws143c::lcd_col_offset);
 const uint16_t xe = static_cast<uint16_t>(x2 + rio_ws143c::lcd_col_offset);
 const uint16_t ys = static_cast<uint16_t>(y1);
 const uint16_t ye = static_cast<uint16_t>(y2);
 const uint8_t caset[4] = {uint8_t(xs >> 8), uint8_t(xs), uint8_t(xe >> 8), uint8_t(xe)};
 const uint8_t raset[4] = {uint8_t(ys >> 8), uint8_t(ys), uint8_t(ye >> 8), uint8_t(ye)};
 return qspi_cmd(0x2A, caset, 4) && qspi_cmd(0x2B, raset, 4);
}

void swap_rgb565_pack(uint8_t* dst, const uint8_t* src, uint32_t w, uint32_t h, uint32_t stride) {
 const uint32_t row_bytes = w * 2u;
 for (uint32_t y = 0; y < h; ++y) {
  const uint8_t* s = src + y * stride;
  uint8_t* d = dst + y * row_bytes;
  for (uint32_t x = 0; x < row_bytes; x += 2) {
   d[x] = s[x + 1];
   d[x + 1] = s[x];
  }
 }
}
} // namespace

bool rio_ws143c_display_init() {
 if (display_inited) return true;

 if (!te_sem) {
  te_sem = xSemaphoreCreateBinary();
  if (!te_sem) return false;
 }
 if (!dma_scratch) {
  dma_scratch = static_cast<uint8_t*>(
      heap_caps_malloc(DMA_SCRATCH_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (!dma_scratch) return false;
 }

 pinMode(rio_ws143c::lcd_rst, OUTPUT);
 digitalWrite(rio_ws143c::lcd_rst, HIGH);
 delay(10);
 digitalWrite(rio_ws143c::lcd_rst, LOW);
 delay(20);
 digitalWrite(rio_ws143c::lcd_rst, HIGH);
 delay(120);

 spi_bus_config_t bus{};
 bus.data0_io_num = rio_ws143c::lcd_d0;
 bus.data1_io_num = rio_ws143c::lcd_d1;
 bus.sclk_io_num  = rio_ws143c::lcd_clk;
 bus.data2_io_num = rio_ws143c::lcd_d2;
 bus.data3_io_num = rio_ws143c::lcd_d3;
 bus.max_transfer_sz = MAX_TRANSFER_BYTES;
 bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD;
 if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;

 spi_device_interface_config_t dev{};
 dev.clock_speed_hz = 40 * 1000 * 1000;
 dev.mode = 0;
 dev.spics_io_num = rio_ws143c::lcd_cs;
 dev.queue_size = 2;
 dev.flags = SPI_DEVICE_HALFDUPLEX;
 if (spi_bus_add_device(SPI2_HOST, &dev, &qspi_dev) != ESP_OK) return false;

 // CO5300 466x466 official Waveshare initialization sequence
 static const uint8_t caset_init[4] = {0x00, 0x06, 0x01, 0xD7};
 static const uint8_t raset_init[4] = {0x00, 0x00, 0x01, 0xD1};
 bool ok = qspi_cmd_u8(0xFE, 0x00);
 ok = ok && qspi_cmd_u8(0xC4, 0x80); // Enable SPI write SRAM
 ok = ok && qspi_cmd_u8(0x3A, 0x55); // RGB565
 ok = ok && qspi_cmd_u8(0x35, 0x00); // TEON (V-blank)
 ok = ok && qspi_cmd_u8(0x53, 0x20); // BCTRL on
 ok = ok && qspi_cmd_u8(0x51, last_bright_hw);
 ok = ok && qspi_cmd_u8(0x36, 0xC0); // MADCTL 180-deg orientation (gap=8)
 ok = ok && qspi_cmd_u8(0x63, 0xFF); // HBM brightness
 ok = ok && qspi_cmd(0x2A, caset_init, 4);
 ok = ok && qspi_cmd(0x2B, raset_init, 4);
 ok = ok && qspi_cmd(0x11, nullptr, 0); // SLPOUT
 delay(100);
 ok = ok && qspi_cmd(0x29, nullptr, 0); // DISPON
 delay(20);
 if (!ok) return false;

 gpio_config_t te_cfg{};
 te_cfg.pin_bit_mask = 1ULL << rio_ws143c::lcd_te;
 te_cfg.mode = GPIO_MODE_INPUT;
 te_cfg.pull_up_en = GPIO_PULLUP_DISABLE;
 te_cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
 te_cfg.intr_type = GPIO_INTR_POSEDGE;
 gpio_config(&te_cfg);
 (void)gpio_install_isr_service(0);
 gpio_isr_handler_add(static_cast<gpio_num_t>(rio_ws143c::lcd_te), te_isr, nullptr);

 panel_awake = true;
 display_inited = true;
 return true;
}

bool rio_ws143c_display_flush(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                              const uint8_t* pixels, uint32_t stride_bytes, void*) {
 if (!display_inited || !qspi_dev || !pixels || dma_pending) return false;
 if (!panel_awake) return true;
 const uint32_t w = static_cast<uint32_t>(x2 - x1 + 1);
 const uint32_t h = static_cast<uint32_t>(y2 - y1 + 1);
 const size_t total = static_cast<size_t>(w) * h * 2u;
 if (!w || !h || total > DMA_SCRATCH_BYTES) return false;

 // Wait for V-blank TE on top-of-frame updates to eliminate tearing, bounded <= 18ms.
 if (y1 == 0 && te_sem) {
  xSemaphoreTake(te_sem, 0);
  (void)xSemaphoreTake(te_sem, pdMS_TO_TICKS(18));
 }

 if (!set_window(x1, y1, x2, y2)) return false;
 swap_rgb565_pack(dma_scratch, pixels, w, h, stride_bytes);

 memset(&pending_tx, 0, sizeof(pending_tx));
 pending_tx.base.flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR | SPI_TRANS_MODE_QIO;
 pending_tx.base.cmd = 0x32;
 pending_tx.base.addr = 0x002C00;
 pending_tx.base.length = total * 8u;
 pending_tx.base.tx_buffer = dma_scratch;
 pending_tx.command_bits = 8;
 pending_tx.address_bits = 24;

 if (spi_device_queue_trans(qspi_dev, &pending_tx.base, pdMS_TO_TICKS(50)) != ESP_OK) {
  return false;
 }
 dma_pending = true;
 return true;
}

bool rio_ws143c_display_wait(void*) {
 if (!dma_pending) return true;
 spi_transaction_t* done = nullptr;
 const esp_err_t e = spi_device_get_trans_result(qspi_dev, &done, pdMS_TO_TICKS(100));
 dma_pending = false;
 return e == ESP_OK;
}

bool rio_ws143c_panel_output(void*, bool awake, uint8_t brightness_pct) {
 if (!display_inited || !qspi_dev) return false;
 (void)rio_ws143c_display_wait(nullptr);
 if (!awake) {
  if (panel_awake) {
   (void)qspi_cmd(0x28, nullptr, 0); // DISPOFF
   (void)qspi_cmd(0x10, nullptr, 0); // SLPIN
   panel_awake = false;
  }
  return true;
 }
 if (!panel_awake) {
  if (!qspi_cmd(0x11, nullptr, 0)) return false; // SLPOUT
  delay(120);
  if (!qspi_cmd(0x29, nullptr, 0)) return false; // DISPON
  panel_awake = true;
 }
 const uint8_t clamped = std::clamp<uint8_t>(brightness_pct, 1, 100);
 const uint8_t hw = static_cast<uint8_t>((uint32_t(clamped) * 255u) / 100u);
 if (hw != last_bright_hw) {
  if (!qspi_cmd_u8(0x51, hw)) return false;
  last_bright_hw = hw;
 }
 return true;
}
#else
bool rio_ws143c_display_init() { return false; }
bool rio_ws143c_display_flush(int32_t, int32_t, int32_t, int32_t, const uint8_t*, uint32_t, void*) { return false; }
bool rio_ws143c_display_wait(void*) { return true; }
bool rio_ws143c_panel_output(void*, bool, uint8_t) { return false; }
#endif
